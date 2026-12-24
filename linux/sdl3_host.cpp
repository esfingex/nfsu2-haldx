// SPDX-License-Identifier: MIT
// SDL3 host for the Linux player. DXVK Native 3.1.1's steamrt-sniper build
// ships the SDL3 WSI, so the window must be an SDL3 SDL_Window.
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <thread>
#include <unordered_map>
#include <cctype>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <fcntl.h>
#include <unistd.h>

#include <SDL3/SDL.h>

#include <haldx/player/d3d9_bridge.h>
#include "guest_runtime.h"
#include "guest_dik.h"
#include <haldx/port/input_remap.h>
#include <haldx/port/antimicrox.h>
#include <haldx/player/anative_window.h>

namespace {

void send_text(const char* utf8) {
    std::vector<uint32_t> characters;
    const auto* p = reinterpret_cast<const unsigned char*>(utf8);
    while (p != nullptr && *p != 0) {
        uint32_t code = *p++;
        if (code >= 0xC0) {
            int extra = (code >= 0xF0) ? 3 : (code >= 0xE0) ? 2 : 1;
            code &= (extra == 3) ? 0x07 : (extra == 2) ? 0x0F : 0x1F;
            for (int i = 0; i < extra && *p != 0; ++i) {
                code = (code << 6) | (*p++ & 0x3F);
            }
        }
        characters.push_back(code);
    }
    if (!characters.empty()) {
        typeGuestText(characters);
    }
}

bool antimicroxRunning() {
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator("/proc", error)) {
        const std::string name = entry.path().filename().string();
        if (name.empty() || !std::isdigit(static_cast<unsigned char>(name[0]))) continue;
        std::ifstream comm(entry.path() / "comm");
        std::string line;
        if (std::getline(comm, line)) {
            while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
            if (line == "antimicrox") return true;
        }
    }
    return false;
}

void logFocus(const char* what) {
    static std::ofstream file = [] {
        std::error_code error;
        const std::string directory = std::filesystem::is_directory("work", error) ? "work/" : "";
        return std::ofstream(directory + "input.log", std::ios::app);
    }();
    if (file) {
        const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        file << now << " " << what << "\n";
        file.flush();
    }
}

void logKeyEvent(const char* name, int dik, bool down) {
    static std::ofstream file = [] {
        std::error_code error;
        const std::string directory = std::filesystem::is_directory("work", error) ? "work/" : "";
        return std::ofstream(directory + "input.log", std::ios::app);
    }();
    if (file) {
        const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        file << now << " " << (down ? "down " : "up   ") << name << " DIK " << std::hex << dik << std::dec << "\n";
        file.flush();
    }
}

void logPadState(const char* what, int index, int value, bool down) {
    static std::ofstream file = [] {
        std::error_code error;
        const std::string directory = std::filesystem::is_directory("work", error) ? "work/" : "";
        return std::ofstream(directory + "pad.log", std::ios::app);
    }();
    if (!file) return;
    file << what << " index=" << index << " value=" << value << (down ? " down" : " up") << "\n";
    file.flush();
}

void captureScreenshot(SDL_Window* window) {
    SDL_PropertiesID properties = SDL_GetWindowProperties(window);
    const Sint64 xid = SDL_GetNumberProperty(properties, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
    const char* display = std::getenv("DISPLAY");
    if (display == nullptr || display[0] == '\0') display = ":0";
    std::error_code error;
    const std::string directory = std::filesystem::is_directory("work", error) ? "work/" : "";
    const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const std::string path = directory + "screenshot-" + std::to_string(stamp) + ".png";
    // DXVK presents through Vulkan and the SDL top-level/frame reads back
    // black or off-screen. xdotool finds the visible client window (the last
    // match for the title), which is the one import can capture.
    (void)xid;
    std::string command = "wid=$(xdotool search --name 'Need for Speed' 2>/dev/null | tail -1); "
                          "if [ -n \"$wid\" ]; then timeout 3 import -display " + std::string(display) +
                          " -window \"$wid\" " + path + " >/dev/null 2>&1; fi";
    std::fprintf(stderr, "nfsu2-player: screenshot %s\n", path.c_str());
    if (std::system(command.c_str()) != 0) {
        std::fprintf(stderr, "nfsu2-player: screenshot command failed: %s\n", command.c_str());
    }
}

} // namespace

int nfsu2_linux_run(const char* executable) {
    if (executable == nullptr || executable[0] == '\0') {
        std::fprintf(stderr, "nfsu2-player: no executable given\n");
        return 2;
    }

    // The shipped DXVK Native build contains the SDL3 WSI.
    setenv("DXVK_WSI_DRIVER", "SDL3", 1);
    // Fast-start implies skipping the intro videos: one flag drives the whole
    // unattended path to career. overwrite=0 keeps an
    // explicit skip_movies=0 in the config in charge.
    if (std::getenv("NFSU2_FAST_START") != nullptr) {
        setenv("NFSU2_SKIP_MOVIES", "1", 0);
    }

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::fprintf(stderr, "nfsu2-player: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    // Gamepads are optional: a missing udev/permission must not stop the game.
    // NFSU2_GAMEPAD=0 disables our SDL bridge so AntiMicroX (pad -> keyboard)
    // is the only input source and the game does not see the pad twice.
    const char* gamepadSetting = std::getenv("NFSU2_GAMEPAD");
    const bool gamepadAllowed = !(gamepadSetting && std::strcmp(gamepadSetting, "0") == 0);
    const char* liveSetting = std::getenv("NFSU2_ANTIMICROX_LIVE");
    auto liveRequested = [&] {
        // AntiMicroX is the editor: by default the player reads the .amgp
        // itself. Live mode (AntiMicroX injecting) is opt-in so a running
        // editor does not silently disable the game's own input.
        if (liveSetting != nullptr && liveSetting[0] != '\0') {
            return std::strcmp(liveSetting, "0") != 0;
        }
        return false;
    };
    bool liveMode = liveRequested();
    bool gamepadEnabled = gamepadAllowed && !liveMode;
    if (liveMode) {
        std::fprintf(stderr, "nfsu2-player: live AntiMicroX mode (profile reader off)\n");
    } else if (antimicroxRunning()) {
        std::fprintf(stderr, "nfsu2-player: WARNING AntiMicroX is running; close it or set antimicrox_live=1 to avoid double input\n");
    }
    if (gamepadEnabled && !SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        std::fprintf(stderr, "nfsu2-player: gamepad subsystem unavailable: %s\n", SDL_GetError());
    } else if (!gamepadEnabled) {
        std::fprintf(stderr, "nfsu2-player: SDL gamepad bridge disabled%s\n",
                     liveMode ? " (live AntiMicroX)" : " (NFSU2_GAMEPAD=0)");
    }

    SDL_Window* window =
        SDL_CreateWindow("Need for Speed: Underground 2 - haldx", 1280, 720,
                         SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
    if (window == nullptr) {
        std::fprintf(stderr, "nfsu2-player: SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_RaiseWindow(window);
    SDL_StartTextInput(window);
    ANativeWindow native_window{window};
    setD3D9HostWindow(&native_window);
    setD3D9RenderSize(1280, 720);
    {
        int pixel_w = 1280, pixel_h = 720;
        SDL_GetWindowSizeInPixels(window, &pixel_w, &pixel_h);
        setD3D9WindowSize(static_cast<unsigned>(pixel_w), static_cast<unsigned>(pixel_h));
    }
    setGuestDisplaySize(1280, 720);
    // Have the game create its D3D9 backbuffer at 16:9 (the window's size)
    // instead of its 4:3 desktop default, so the widescreen FOV/HUD hooks and
    // the presentation cover the same aspect and nothing is stretched.
    setGuestResolution(1280, 720);

    const bool screenshotsEnabled = std::getenv("NFSU2_SCREENSHOTS") != nullptr ||
                                    std::getenv("NFSU2_AUTO_SHOT_MS") != nullptr;
    long long autoShotMs = 0;
    if (screenshotsEnabled) {
        if (const char* value = std::getenv("NFSU2_AUTO_SHOT_MS")) {
            autoShotMs = std::atoll(value);
        }
    }
    auto lastShot = std::chrono::steady_clock::now();

    SDL_Gamepad* gamepad = nullptr;
    float padAxes[6] = {0, 0, 0, 0, 0, 0};
    uint32_t padButtons = 0;
    int padHatX = 0, padHatY = 0;
    auto publishPad = [&] {
        setGuestPad(padAxes, padButtons, padHatX, padHatY);
    };
    auto setPadBit = [&](unsigned bit, bool down) {
        if (down) padButtons |= 1u << bit;
        else padButtons &= ~(1u << bit);
    };
    auto openPad = [&](SDL_JoystickID id) {
        if (gamepad != nullptr) return;
        gamepad = SDL_OpenGamepad(id);
        if (gamepad != nullptr) {
            setGuestPadConnected(true);
            std::fprintf(stderr, "nfsu2-player: gamepad %s\n", SDL_GetGamepadName(gamepad));
        }
    };
    auto closePad = [&] {
        if (gamepad != nullptr) {
            SDL_CloseGamepad(gamepad);
            gamepad = nullptr;
            setGuestPadConnected(false);
        }
    };
    if (gamepadEnabled) {
        int count = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&count);
        if (ids != nullptr) {
            if (count > 0) openPad(ids[0]);
            SDL_free(ids);
        }
    }

    const bool padDebug = std::getenv("NFSU2_PAD_DEBUG") != nullptr;
    const haldx::port::InputRemap remap = haldx::port::parseInputRemap(
        std::getenv("NFSU2_KEYMAP"), std::getenv("NFSU2_PADMAP"),
        std::getenv("NFSU2_PADBUTTONMAP"),
        std::getenv("NFSU2_LOG_KEYS") != nullptr);

    // AntiMicroX is used as the editor; the player reads the same .amgp and
    // injects the mapped guest keys. Reloaded when the file changes.
    const char* profilePathRaw = std::getenv("NFSU2_ANTIMICROX_PROFILE");
    const std::string profilePath = profilePathRaw ? profilePathRaw : "";
    haldx::port::AntimicroxProfile amProfile;
    std::filesystem::file_time_type profileTime{};
    auto reloadProfile = [&] {
        if (profilePath.empty()) return;
        std::error_code error;
        auto stamp = std::filesystem::last_write_time(profilePath, error);
        if (error) return;
        profileTime = stamp;
        auto next = haldx::port::loadAntimicroxProfile(profilePath);
        if (next.valid) {
            amProfile = std::move(next);
            std::fprintf(stderr, "nfsu2-player: AntiMicroX profile %s (%zu buttons, %zu dpad)\n",
                         profilePath.c_str(), amProfile.buttons.size(), amProfile.dpad.size());
        } else {
            std::fprintf(stderr, "nfsu2-player: ignoring invalid/partial profile %s\n", profilePath.c_str());
        }
    };
    if (!liveMode) reloadProfile();
    auto profileChecked = std::chrono::steady_clock::now();
    if (!remap.pad.empty()) {
        // The user asked for pad buttons; advertise the virtual pad so the game
        // accepts them (Android touch overlay does the same).
        setGuestPadConnected(true);
    }

    std::string status;
    std::atomic<bool> done{false};
    std::thread guest([&] {
        try {
            status = connectGuestRuntime(executable);
        } catch (const std::exception& error) {
            char where[48];
            std::snprintf(where, sizeof where, " (guest %08x)", guestCurrentFunction());
            status = std::string("exception: ") + error.what() + where;
        } catch (...) {
            status = "unknown exception";
        }
        done.store(true, std::memory_order_release);
    });

    bool running = true;
    bool surface_acknowledged = false;
    bool reported = false;
    int key_count = 0;
    bool name_injected = false;
    bool windowActivationPosted = false;
    const bool inject_name = std::getenv("NFSU2_TYPE_NAME") != nullptr;
    long long name_inject_ms = 6000;
    if (const char* at = std::getenv("NFSU2_TYPE_NAME_AT")) {
        const long long parsed = std::atoll(at);
        if (parsed >= 0) name_inject_ms = parsed;
    }
    // Entries: "at_ms:scan" (tap, 120ms hold) or "at_ms:scan:hold_ms"
    // (press held for hold_ms). Scan is hex.  R2: the
    // hold form drives WASD scenarios in the functional harness.
    struct ScriptedKey {
        long long at_ms;
        unsigned scan;
        long long hold_ms = 120;
        bool sent = false;
        long long release_ms = -1;
    };
    std::vector<ScriptedKey> scripted_keys;
    if (const char* script = std::getenv("NFSU2_KEY_SCRIPT")) {
        std::string remaining(script);
        size_t position = 0;
        while (position < remaining.size()) {
            const size_t comma = remaining.find(',', position);
            const std::string entry = remaining.substr(
                position, comma == std::string::npos ? std::string::npos : comma - position);
            const size_t colon = entry.find(':');
            if (colon != std::string::npos) {
                const long long at = std::atoll(entry.substr(0, colon).c_str());
                const size_t second_colon = entry.find(':', colon + 1);
                const std::string scan_field = second_colon == std::string::npos
                    ? entry.substr(colon + 1)
                    : entry.substr(colon + 1, second_colon - colon - 1);
                const unsigned scan =
                    static_cast<unsigned>(std::strtoul(scan_field.c_str(), nullptr, 16));
                long long hold = 120;
                if (second_colon != std::string::npos) {
                    hold = std::atoll(entry.substr(second_colon + 1).c_str());
                }
                if (at >= 0 && scan < 256 && hold > 0) {
                    scripted_keys.push_back({at, scan, hold});
                }
            }
            if (comma == std::string::npos) break;
            position = comma + 1;
        }
    }
    // Fast-start: step navigation. The runtime publishes
    // the last SetActionMap install in inputMapPhase (2 = frontend menu map,
    // 3 = driving) and counts every real install in inputMapEpoch. Each
    // frontend-map install is one menu screen: the next recipe key fires
    // 1.5s after it. Entries "scan[:hold]" (scan hex, hold ms; default 120).
    // Default "1c" = advance one screen.
    extern std::atomic<unsigned> inputMapPhase;
    extern std::atomic<unsigned> inputMapEpoch;
    extern std::atomic<int> screenActivateRequest;
    void hotPushCommand(const std::string& line);
    struct FastKey { unsigned scan; long long hold_ms; };
    std::vector<FastKey> fast_keys;
    const bool fast_start = std::getenv("NFSU2_FAST_START") != nullptr;
    if (fast_start) {
        const char* recipe = std::getenv("NFSU2_FAST_START_KEYS");
        // Default: the user's career walk — Enter (title), Enter (profile
        // load), Left + Enter + Enter (into the career / open world).
        std::string remaining = recipe ? std::string(recipe) : std::string("1c,1c,cb,1c,1c");
        size_t position = 0;
        while (position < remaining.size()) {
            const size_t comma = remaining.find(',', position);
            const std::string entry = remaining.substr(
                position, comma == std::string::npos ? std::string::npos : comma - position);
            const size_t colon = entry.find(':');
            const std::string scan_field =
                colon == std::string::npos ? entry : entry.substr(0, colon);
            const unsigned scan =
                static_cast<unsigned>(std::strtoul(scan_field.c_str(), nullptr, 16));
            long long hold = 120;
            if (colon != std::string::npos) {
                hold = std::atoll(entry.substr(colon + 1).c_str());
            }
            if (scan < 256 && hold > 0) {
                fast_keys.push_back({scan, hold});
            }
            if (comma == std::string::npos) break;
            position = comma + 1;
        }
    }
    unsigned fast_epoch_seen = 0;
    size_t fast_step = 0;

    // Key-control channel: NFSU2_KEY_CONTROL=<fifo path>.
    // Lines "scan[:hold][:delay]" or comma lists fire the scripted-key
    // machinery immediately (delay in ms before the press). Opened O_RDWR so
    // writers can come and go; host thread only.
    int control_fd = -1;
    std::string control_pending;
    if (const char* kc = std::getenv("NFSU2_KEY_CONTROL")) {
        control_fd = open(kc, O_RDWR | O_NONBLOCK);
        if (control_fd < 0) {
            std::fprintf(stderr, "nfsu2-player: key control open failed: %s\n", strerror(errno));
        } else {
            std::fprintf(stderr, "nfsu2-player: key control listening on %s\n", kc);
        }
    }
    const auto started = std::chrono::steady_clock::now();
    int window_width = 1280;
    int window_height = 720;

    // Native FEng overlays (pause/map/messages): while open, the guest is
    // frozen after the overlay frame is presented; keys drive the overlay
    // state and send a command back to the guest thread on resume.
    bool overlayPaused = false;
    bool overlayOpening = false;
    bool overlayFreezePending = false;
    std::chrono::steady_clock::time_point overlayFreezeAt{};
    std::chrono::steady_clock::time_point overlayOpeningAt{};
    auto sendHostKey = [&](unsigned dik, bool down) {
        if (overlayPaused) {
            const int kind = guestOverlayActiveKind();
            // The overlay command was just queued on the guest thread; swallow
            // keys until it publishes its kind so the opening key (or a fast
            // second Escape) never leaks to the game/native menu.
            if (kind == 0) return;
            if (kind == 1 && guestOverlayPauseNative()) {
                // The native pause UI owns its keys (Escape/Back resumes it,
                // arrows/Enter navigate, action map switches itself).
                setGuestKey(static_cast<unsigned>(dik), down);
                return;
            }
            if (down) {
                int command = 0;
                if (dik == 0x01) {
                    // In a pause submenu or SMS message view Escape is the
                    // native Menu Back action (return to the parent list);
                    // only close the whole overlay from the root/mailbox/map.
                    if (!((kind == 1 || kind == 3) && guestOverlayHasSubmenu())) command = 1;
                }
                else if (dik == 0x32) {                             // M: toggle/switch map
                    if (kind == 2) command = 1;
                    else if (kind == 3) command = 2;
                } else if (dik == 0x0f) {                           // Tab: toggle/switch SMS
                    if (kind == 3) command = 1;
                    else if (kind == 2) command = 3;
                }
                if (command) {
                    // Release any movement keys before the guest thread
                    // resumes; key-ups sent while the host swallowed input
                    // must not leave W/A/S/D latched in the guest.
                    clearGuestInput();
                    setGuestPaused(false);
                    setGuestAudioMuted(false);
                    overlayPaused = false;
                    overlayFreezePending = false;
                    guestOverlaySendCommand(command);
                    std::fprintf(stderr, "nfsu2-player: overlay command %d (kind=%d)\n",
                                 command, kind);
                    return;
                }
            }
            // All live overlays receive navigation keys (arrows, Enter/
            // KP-Enter) so the native pause/map/SMS FEng screens respond;
            // M/Tab/Escape control keys are handled above as host commands.
            if (kind != 0) {
                setGuestKey(static_cast<unsigned>(dik), down);
            }
            return;
        }
        const bool hotkey = down && guestDrivingControls() && guestOverlayActiveKind() == 0 &&
                            guestFreeRoamHotkeysAllowed() &&
                            (dik == 0x01 || dik == 0x32 || dik == 0x0f);
        if (hotkey) {
            // Queue the overlay command directly instead of also injecting the
            // hotkey into the guest keyboard: the deferred buffered event was
            // delivered after the menu action map was installed and acted as
            // the menu "back" action inside the freshly opened pause.
            const int command = dik == 0x01 ? 4 : (dik == 0x32 ? 2 : 3);
            overlayPaused = true;
            overlayOpening = true;
            overlayOpeningAt = std::chrono::steady_clock::now();
            overlayFreezePending = false;
            guestOverlaySendCommand(command);
            std::fprintf(stderr, "nfsu2-player: overlay open command %d\n", command);
            return;
        }
        // Enter engages the current world marker (race, shop, garage,
        // cover shoot). The native input-action listener that would reach
        // Player::HandleAction (0x602BD0) is not wired in this runtime, so
        // intercept Enter only while a free-roam marker is actually ready and
        // queue the guest-side bridge that runs the same native
        // validation/snapshot/coordinator event. During an engage dialog,
        // entry cutscene (ShopEnter1/DynoEnter NIS), loading or the dyno-shop
        // menu the key is forwarded to the guest so the game's own skip/confirm
        // handling runs instead of restarting the same entry.
        if (dik == 0x1c && guestDrivingControls() && guestOverlayActiveKind() == 0 &&
            guestEngageEnterReady()) {
            if (down) guestOverlaySendCommand(5);
            return;
        }
        // Diagnostic only: when Enter is pressed in free roam but the host
        // gate is not ready (marker missing, manager busy, dialog/flag stuck),
        // ask the guest thread to record why; Enter still reaches the guest.
        if (dik == 0x1c && down && guestDrivingControls() && guestOverlayActiveKind() == 0 &&
            guestFreeRoamHotkeysAllowed() && !guestEngageEnterReady()) {
            guestOverlaySendCommand(6);
        }
        setGuestKey(dik, down);
    };

    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
            case SDL_EVENT_QUIT:
                running = false;
                break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP: {
                if (screenshotsEnabled && !event.key.repeat &&
                    event.type == SDL_EVENT_KEY_DOWN &&
                    (event.key.scancode == SDL_SCANCODE_F11 ||
                     event.key.scancode == SDL_SCANCODE_F12 ||
                     event.key.scancode == SDL_SCANCODE_PRINTSCREEN)) {
                    captureScreenshot(window);
                }
                if (!event.key.repeat) {
                    const bool down = event.type == SDL_EVENT_KEY_DOWN;
                    int dik = dik_from_scancode(event.key.scancode);
                    if (auto mapped = remap.keys.find(event.key.scancode); mapped != remap.keys.end()) {
                        dik = mapped->second;
                    }
                    if (remap.log) {
                        const char* name = SDL_GetScancodeName(event.key.scancode);
                        std::fprintf(stderr, "nfsu2-player: key %s -> DIK %02x (%s)\n",
                                     name, dik, down ? "down" : "up");
                        logKeyEvent(name, dik, down);
                    }
                    if (dik != 0) {
                        sendHostKey(static_cast<unsigned>(dik), down);
                    }
                    if (auto mapped = remap.pad.find(event.key.scancode); mapped != remap.pad.end()) {
                        setGuestPadButton(static_cast<unsigned>(mapped->second), down);
                    }
                }
                break;
            }
            case SDL_EVENT_TEXT_INPUT:
                send_text(event.text.text);
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (window_width > 0 && window_height > 0) {
                    setGuestPointer(event.motion.x / static_cast<float>(window_width),
                                    event.motion.y / static_cast<float>(window_height), 1);
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP: {
                const bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                const float x = window_width > 0
                                    ? event.button.x / static_cast<float>(window_width)
                                    : 0.0f;
                const float y = window_height > 0
                                    ? event.button.y / static_cast<float>(window_height)
                                    : 0.0f;
                if (event.button.button == SDL_BUTTON_LEFT) {
                    setGuestPointer(x, y, down ? 0 : 2);
                } else if (event.button.button == SDL_BUTTON_MIDDLE) {
                    setGuestPointerMiddle(x, y, down ? 0 : 2, 0, 0);
                }
                break;
            }
            case SDL_EVENT_GAMEPAD_ADDED:
                if (gamepadEnabled) openPad(event.gdevice.which);
                break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                if (gamepadEnabled) closePad();
                break;
            case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
                if (!gamepadEnabled) break;
                float value = static_cast<float>(event.gaxis.value) / 32767.0f;
                if (std::fabs(value) < 0.10f) value = 0.0f;
                switch (event.gaxis.axis) {
                case SDL_GAMEPAD_AXIS_LEFTX: padAxes[0] = value; break;
                case SDL_GAMEPAD_AXIS_LEFTY: padAxes[1] = value; break;
                case SDL_GAMEPAD_AXIS_RIGHTX: padAxes[3] = value; break;
                case SDL_GAMEPAD_AXIS_RIGHTY: padAxes[4] = value; break;
                case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
                    padAxes[2] = -value;
                    setPadBit(10, value > 0.5f);
                    break;
                case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
                    padAxes[2] = value;
                    setPadBit(11, value > 0.5f);
                    break;
                default: break;
                }
                if (padDebug) logPadState("axis", event.gaxis.axis, event.gaxis.value, true);
                publishPad();
                break;
            }
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            case SDL_EVENT_GAMEPAD_BUTTON_UP: {
                if (!gamepadEnabled) break;
                const bool down = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
                int antiButton = 0;
                switch (event.gbutton.button) {
                case SDL_GAMEPAD_BUTTON_SOUTH: antiButton = 1; break;
                case SDL_GAMEPAD_BUTTON_EAST:  antiButton = 2; break;
                case SDL_GAMEPAD_BUTTON_WEST:  antiButton = 3; break;
                case SDL_GAMEPAD_BUTTON_NORTH: antiButton = 4; break;
                case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:  antiButton = 5; break;
                case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: antiButton = 6; break;
                case SDL_GAMEPAD_BUTTON_BACK:  antiButton = 7; break;
                case SDL_GAMEPAD_BUTTON_START: antiButton = 8; break;
                case SDL_GAMEPAD_BUTTON_LEFT_STICK:  antiButton = 9; break;
                case SDL_GAMEPAD_BUTTON_RIGHT_STICK: antiButton = 10; break;
                default: break;
                }
                int dpadIndex = 0;
                switch (event.gbutton.button) {
                case SDL_GAMEPAD_BUTTON_DPAD_UP:    dpadIndex = 1; break;
                case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: dpadIndex = 2; break;
                case SDL_GAMEPAD_BUTTON_DPAD_DOWN:  dpadIndex = 3; break;
                case SDL_GAMEPAD_BUTTON_DPAD_LEFT:  dpadIndex = 4; break;
                default: break;
                }
                bool mapped = false;
                if (antiButton != 0) {
                    auto entry = amProfile.buttons.find(antiButton);
                    if (entry != amProfile.buttons.end()) {
                        const int dik = haldx::port::qtKeyToDik(entry->second);
                        if (dik != 0) {
                            sendHostKey(static_cast<unsigned>(dik), down);
                            mapped = true;
                        }
                    }
                } else if (dpadIndex != 0) {
                    auto entry = amProfile.dpad.find(dpadIndex);
                    if (entry != amProfile.dpad.end()) {
                        const int dik = haldx::port::qtKeyToDik(entry->second);
                        if (dik != 0) {
                            sendHostKey(static_cast<unsigned>(dik), down);
                            mapped = true;
                        }
                    }
                }
                if (!mapped) {
                    int bit = -1;
                    switch (event.gbutton.button) {
                    case SDL_GAMEPAD_BUTTON_SOUTH: bit = 0; break;
                    case SDL_GAMEPAD_BUTTON_EAST:  bit = 1; break;
                    case SDL_GAMEPAD_BUTTON_WEST:  bit = 2; break;
                    case SDL_GAMEPAD_BUTTON_NORTH: bit = 3; break;
                    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:  bit = 4; break;
                    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: bit = 5; break;
                    case SDL_GAMEPAD_BUTTON_BACK:  bit = 6; break;
                    case SDL_GAMEPAD_BUTTON_START: bit = 7; break;
                    case SDL_GAMEPAD_BUTTON_LEFT_STICK:  bit = 8; break;
                    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: bit = 9; break;
                    case SDL_GAMEPAD_BUTTON_DPAD_UP:    bit = 12; break;
                    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:  bit = 13; break;
                    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:  bit = 14; break;
                    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: bit = 15; break;
                    default: break;
                    }
                    if (auto overrideBit = remap.padButtons.find(event.gbutton.button); overrideBit != remap.padButtons.end()) {
                        bit = overrideBit->second;
                    }
                    if (bit >= 0) setPadBit(static_cast<unsigned>(bit), down);
                    switch (event.gbutton.button) {
                    case SDL_GAMEPAD_BUTTON_DPAD_UP:    padHatY = down ? -1 : 0; break;
                    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:  padHatY = down ? 1 : 0; break;
                    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:  padHatX = down ? -1 : 0; break;
                    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: padHatX = down ? 1 : 0; break;
                    default: break;
                    }
                }
                if (padDebug && mapped) logPadState("profile", event.gbutton.button, antiButton, down);
                if (padDebug) logPadState("button", event.gbutton.button, mapped ? -1 : antiButton, down);
                publishPad();
                break;
            }
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                // Releases held keys; otherwise a lost key-up leaves Enter or a
                // steering key stuck and later presses are ignored.
                logFocus("focus lost");
                clearGuestInput();
                break;
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
                logFocus("focus gained");
                break;
            case SDL_EVENT_WINDOW_RESIZED:
                window_width = event.window.data1;
                window_height = event.window.data2;
                setGuestDisplaySize(static_cast<unsigned>(window_width),
                                    static_cast<unsigned>(window_height));
                setD3D9RenderSize(static_cast<unsigned>(window_width),
                                  static_cast<unsigned>(window_height));
                {
                    int pixel_w = 0, pixel_h = 0;
                    if (SDL_GetWindowSizeInPixels(window, &pixel_w, &pixel_h)) {
                        setD3D9WindowSize(static_cast<unsigned>(pixel_w),
                                          static_cast<unsigned>(pixel_h));
                    }
                }
                break;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
                int pixel_w = event.window.data1, pixel_h = event.window.data2;
                if (pixel_w <= 0 || pixel_h <= 0) {
                    SDL_GetWindowSizeInPixels(window, &pixel_w, &pixel_h);
                }
                setD3D9WindowSize(static_cast<unsigned>(pixel_w),
                                  static_cast<unsigned>(pixel_h));
                break;
            }
            default:
                break;
            }
        }

        {
            const auto now = std::chrono::steady_clock::now();
            const int kind = guestOverlayActiveKind();
            if (takeGuestOverlayFreezeRequest()) {
                // Drop held driving keys as soon as the overlay opens so the
                // car does not keep accelerating. Do this even while already
                // paused/opening so a hotkey down never stays latched.
                clearGuestInput();
                if (kind != 0) {
                    overlayPaused = true;
                    overlayOpening = false;
                    overlayFreezePending = false;
                    std::fprintf(stderr, "nfsu2-player: overlay live-paused kind=%d\n", kind);
                } else {
                    overlayFreezePending = true;
                    overlayFreezeAt = now + std::chrono::milliseconds(420);
                }
            }
            if (overlayOpening) {
                if (kind != 0) {
                    overlayOpening = false;
                } else if (now - overlayOpeningAt > std::chrono::milliseconds(1500)) {
                    // The guest never opened an overlay (hotkey ignored); let
                    // input flow to the game again.
                    overlayOpening = false;
                    overlayPaused = false;
                    overlayFreezePending = false;
                    std::fprintf(stderr, "nfsu2-player: overlay open timed out\n");
                }
            } else if (overlayPaused && kind == 0) {
                // The native screen flow (or a host command already processed)
                // closed the overlay on the guest side; release host capture so
                // driving/map/SMS keys are not swallowed forever.
                overlayPaused = false;
                overlayFreezePending = false;
                std::fprintf(stderr, "nfsu2-player: overlay released by guest\n");
            }
            if (overlayFreezePending && now >= overlayFreezeAt) {
                overlayFreezePending = false;
                if (kind != 0 && !overlayPaused) {
                    clearGuestInput();
                    overlayPaused = true;
                    overlayOpening = false;
                    std::fprintf(stderr, "nfsu2-player: overlay live-paused kind=%d\n", kind);
                }
            }
        }

        if (!surface_acknowledged && d3d9RequestsSurface()) {
            acknowledgeD3D9Surface(true);
            surface_acknowledged = true;
        }

        const long long elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started).count();
        if (inject_name && !name_injected && elapsed_ms > name_inject_ms) {
            send_text("Player");
            setGuestKey(0x1C, true);
            setGuestKey(0x1C, false);
            name_injected = true;
            std::fprintf(stderr, "nfsu2-player: synthetic profile name\n");
        } else if (!inject_name && std::getenv("NFSU2_SYNTHETIC_KEYS") && key_count < 12 &&
            std::chrono::steady_clock::now() - started > std::chrono::seconds(5 * (key_count + 1))) {
            const unsigned key = (key_count % 2 == 0) ? 0x1C : 0x01; // Enter, Escape
            setGuestKey(key, true);
            setGuestKey(key, false);
            ++key_count;
            std::fprintf(stderr, "nfsu2-player: synthetic key %u (%d)\n", key, key_count);
        }
        {
            const auto now = std::chrono::steady_clock::now();
            static auto modeChecked = now;
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - modeChecked).count() >= 1500) {
                modeChecked = now;
                const bool nowLive = liveRequested();
                if (nowLive != liveMode) {
                    liveMode = nowLive;
                    if (liveMode) {
                        closePad();
                        gamepadEnabled = false;
                        amProfile = haldx::port::AntimicroxProfile{};
                        std::fprintf(stderr, "nfsu2-player: AntiMicroX detected -> live mode\n");
                    } else {
                        gamepadEnabled = gamepadAllowed;
                        reloadProfile();
                        int count = 0;
                        SDL_JoystickID* ids = SDL_GetGamepads(&count);
                        if (ids != nullptr) {
                            if (count > 0) openPad(ids[0]);
                            SDL_free(ids);
                        }
                        std::fprintf(stderr, "nfsu2-player: AntiMicroX closed -> static .amgp mode\n");
                    }
                } else if (!liveMode && gamepadEnabled && gamepad == nullptr) {
                    int count = 0;
                    SDL_JoystickID* ids = SDL_GetGamepads(&count);
                    if (ids != nullptr) {
                        if (count > 0) openPad(ids[0]);
                        SDL_free(ids);
                    }
                }
            }
        }
        if (!liveMode && !profilePath.empty()) {
            const auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - profileChecked).count() >= 1000) {
                profileChecked = now;
                std::error_code error;
                auto stamp = std::filesystem::last_write_time(profilePath, error);
                if (!error && stamp != profileTime) reloadProfile();
            }
        }
        if (autoShotMs > 0 &&
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - lastShot).count() >= autoShotMs) {
            captureScreenshot(window);
            lastShot = std::chrono::steady_clock::now();
        }
        if (std::getenv("NFSU2_INPUT_ACTIVATE") && !windowActivationPosted &&
            elapsed_ms > 15000) {
            windowActivationPosted = true;
            guest_post_window_activation();
        }
        for (auto& key : scripted_keys) {
            if (!key.sent && elapsed_ms >= key.at_ms) {
                if (screenshotsEnabled && key.scan == 0x58) {
                    captureScreenshot(window);
                }
                sendHostKey(key.scan, true);
                key.release_ms = elapsed_ms + key.hold_ms;
                key.sent = true;
                std::fprintf(stderr, "nfsu2-player: scripted key down scan=%02x at=%lldms hold=%lldms\n",
                             key.scan, key.at_ms, key.hold_ms);
            } else if (key.sent && key.release_ms >= 0 && elapsed_ms >= key.release_ms) {
                sendHostKey(key.scan, false);
                key.release_ms = -1;
                std::fprintf(stderr, "nfsu2-player: scripted key up scan=%02x\n", key.scan);
            }
        }

        if (fast_start) {
            const unsigned epoch = inputMapEpoch.load(std::memory_order_relaxed);
            if (epoch != fast_epoch_seen) {
                const bool frontend = inputMapPhase.load(std::memory_order_relaxed) == 2;
                fast_epoch_seen = epoch;
                if (frontend && fast_step < fast_keys.size()) {
                    const FastKey& key = fast_keys[fast_step];
                    scripted_keys.push_back({elapsed_ms + 1500, key.scan, key.hold_ms});
                    std::fprintf(stderr,
                                 "nfsu2-player: fast-start step %zu/%zu scan=%02x hold=%lldms\n",
                                 fast_step + 1, fast_keys.size(), key.scan, key.hold_ms);
                    ++fast_step;
                }
            }
        }

        if (control_fd >= 0) {
            char control_buf[512];
            ssize_t control_n;
            while ((control_n = read(control_fd, control_buf, sizeof control_buf)) > 0) {
                control_pending.append(control_buf, static_cast<size_t>(control_n));
                size_t newline;
                while ((newline = control_pending.find('\n')) != std::string::npos) {
                    const std::string line = control_pending.substr(0, newline);
                    control_pending.erase(0, newline + 1);
                    size_t pos = 0;
                    while (pos < line.size()) {
                        const size_t comma = line.find(',', pos);
                        const std::string entry = line.substr(
                            pos, comma == std::string::npos ? std::string::npos : comma - pos);
                        // hot commands go to the guest thread verbatim
                        if (entry.rfind("call", 0) == 0 || entry.rfind("w ", 0) == 0 ||
                            entry.rfind("r ", 0) == 0) {
                            hotPushCommand(entry);
                            std::fprintf(stderr, "nfsu2-player: hot command queued: %s\n", entry.c_str());
                            if (comma == std::string::npos) break;
                            pos = comma + 1;
                            continue;
                        }
                        // "s<i>" activates frontend screen i (guest thread); otherwise scan[:hold][:delay]
                        if (!entry.empty() && entry[0] == 's' &&
                            entry.find_first_not_of("0123456789", 1) == std::string::npos) {
                            const int screen_index = std::atoi(entry.c_str() + 1);
                            if (screen_index >= 0 && screen_index < 8) {
                                screenActivateRequest.store(screen_index);
                                std::fprintf(stderr, "nfsu2-player: key-control screen activate %d\n",
                                             screen_index);
                            } else {
                                std::fprintf(stderr, "nfsu2-player: key-control screen index out of range: %s\n",
                                             entry.c_str());
                            }
                            if (comma == std::string::npos) break;
                            pos = comma + 1;
                            continue;
                        }
                        // fields: scan[:hold[:delay]]
                        const size_t c1 = entry.find(':');
                        const std::string scan_field =
                            c1 == std::string::npos ? entry : entry.substr(0, c1);
                        const unsigned scan =
                            static_cast<unsigned>(std::strtoul(scan_field.c_str(), nullptr, 16));
                        long long hold = 120, delay = 0;
                        if (c1 != std::string::npos) {
                            const size_t c2 = entry.find(':', c1 + 1);
                            if (c2 == std::string::npos) {
                                hold = std::atoll(entry.substr(c1 + 1).c_str());
                            } else {
                                hold = std::atoll(entry.substr(c1 + 1, c2 - c1 - 1).c_str());
                                delay = std::atoll(entry.substr(c2 + 1).c_str());
                            }
                        }
                        if (scan < 256 && hold > 0 && delay >= 0) {
                            scripted_keys.push_back({elapsed_ms + delay, scan, hold});
                            std::fprintf(stderr,
                                         "nfsu2-player: key-control scan=%02x hold=%lldms delay=%lldms\n",
                                         scan, hold, delay);
                        }
                        if (comma == std::string::npos) break;
                        pos = comma + 1;
                    }
                }
            }
        }

        if (done.load(std::memory_order_acquire) && !reported) {
            std::fprintf(stderr, "nfsu2-player: guest stopped: %s\n", status.c_str());
            const char* tele = std::getenv("NFSU2_TELEMETRY");
            const bool telemetry = tele && *tele && std::strcmp(tele, "0") != 0 &&
                std::strcmp(tele, "false") != 0 && std::strcmp(tele, "off") != 0;
            std::error_code ec;
            if (telemetry && std::filesystem::is_directory("work", ec)) {
                const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count();
                if (FILE* fp = std::fopen("work/action.log", "a")) {
                    std::fprintf(fp, "%lld [ERROR] player: guest stopped: %s\n",
                                 static_cast<long long>(ms), status.c_str());
                    std::fclose(fp);
                }
            }
            reported = true;
        }

        SDL_Delay(1);
    }

    requestGuestRuntimeStop();
    if (guest.joinable()) {
        guest.join();
    }
    setD3D9HostWindow(nullptr);
    SDL_DestroyWindow(window);
    SDL_Quit();

    if (!reported) {
        std::fprintf(stderr, "nfsu2-player: guest stopped: %s\n", status.c_str());
        const char* tele = std::getenv("NFSU2_TELEMETRY");
        const bool telemetry = tele && *tele && std::strcmp(tele, "0") != 0 &&
            std::strcmp(tele, "false") != 0 && std::strcmp(tele, "off") != 0;
        std::error_code ec;
        if (telemetry && std::filesystem::is_directory("work", ec)) {
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            if (FILE* fp = std::fopen("work/action.log", "a")) {
                std::fprintf(fp, "%lld [ERROR] player: guest stopped: %s\n",
                             static_cast<long long>(ms), status.c_str());
                std::fclose(fp);
            }
        }
    }
    return 0;
}
