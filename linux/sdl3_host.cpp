// SPDX-License-Identifier: MIT
// NFSU2 Linux player glue on top of haldx's generic SDL3 host kit.
//
// The window, SDL event loop, D3D9 host-window binding, keyboard/pad
// translation, remapping, AntiMicroX profile handling, screenshots and resize
// policy live in haldx::player::Sdl3Host. This file keeps only NFSU2 policy:
// guest runtime thread, overlay/engage hotkeys, fast-start, scripted key
// probes, telemetry and config-driven toggles.
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include <haldx/player/sdl3_host.h>
#include <haldx/port/input_remap.h>

#include "guest_runtime.h"

namespace {

struct HostCallbacks {
    std::function<void(unsigned, bool)> guest_key;
    std::function<void(unsigned, bool)> pad_button;
    std::function<void(const float*, uint32_t, int, int)> pad_state;
    std::function<void(bool)> pad_connected;
    std::function<void(const std::vector<uint32_t>&)> text;
    std::function<void(float, float, int)> pointer;
    std::function<void(float, float, int, float, float)> pointer_middle;
    std::function<void(unsigned, unsigned)> display_size;
    std::function<void()> focus_lost;
    std::function<void()> quit;
};

void on_guest_key(void* user, unsigned dik, bool down) {
    static_cast<HostCallbacks*>(user)->guest_key(dik, down);
}

void on_pad_button(void* user, unsigned bit, bool down) {
    static_cast<HostCallbacks*>(user)->pad_button(bit, down);
}

void on_pad_state(void* user, const float axes[6], uint32_t buttons, int hat_x, int hat_y) {
    static_cast<HostCallbacks*>(user)->pad_state(axes, buttons, hat_x, hat_y);
}

void on_pad_connected(void* user, bool connected) {
    static_cast<HostCallbacks*>(user)->pad_connected(connected);
}

void on_text(void* user, const std::vector<uint32_t>& characters) {
    static_cast<HostCallbacks*>(user)->text(characters);
}

void on_pointer(void* user, float x, float y, int phase) {
    static_cast<HostCallbacks*>(user)->pointer(x, y, phase);
}

void on_pointer_middle(void* user, float x, float y, int phase, float dx, float dy) {
    static_cast<HostCallbacks*>(user)->pointer_middle(x, y, phase, dx, dy);
}

void on_display_size(void* user, unsigned width, unsigned height) {
    static_cast<HostCallbacks*>(user)->display_size(width, height);
}

void on_focus_lost(void* user) {
    static_cast<HostCallbacks*>(user)->focus_lost();
}

void on_quit(void* user) {
    static_cast<HostCallbacks*>(user)->quit();
}

bool telemetryEnabled() {
    const char* tele = std::getenv("NFSU2_TELEMETRY");
    return tele != nullptr && tele[0] != '\0' && std::strcmp(tele, "0") != 0 &&
           std::strcmp(tele, "false") != 0 && std::strcmp(tele, "off") != 0;
}

void logGuestStopped(const std::string& status) {
    std::fprintf(stderr, "nfsu2-player: guest stopped: %s\n", status.c_str());
    if (!telemetryEnabled()) {
        return;
    }
    std::error_code ec;
    if (!std::filesystem::is_directory("work", ec)) {
        return;
    }
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::system_clock::now().time_since_epoch())
                        .count();
    if (FILE* fp = std::fopen("work/action.log", "a")) {
        std::fprintf(fp, "%lld [ERROR] player: guest stopped: %s\n", static_cast<long long>(ms),
                     status.c_str());
        std::fclose(fp);
    }
}

} // namespace

int nfsu2_linux_run(const char* executable) {
    if (executable == nullptr || executable[0] == '\0') {
        std::fprintf(stderr, "nfsu2-player: no executable given\n");
        return 2;
    }

    // Fast-start implies skipping the intro videos: one flag drives the whole
    // unattended path to career. overwrite=0 keeps an
    // explicit skip_movies=0 in the config in charge.
    if (std::getenv("NFSU2_FAST_START") != nullptr) {
        setenv("NFSU2_SKIP_MOVIES", "1", 0);
    }

    const char* gamepad_setting = std::getenv("NFSU2_GAMEPAD");
    const bool gamepad_allowed =
        !(gamepad_setting != nullptr && std::strcmp(gamepad_setting, "0") == 0);
    const char* live_setting = std::getenv("NFSU2_ANTIMICROX_LIVE");
    const bool live_mode =
        live_setting != nullptr && live_setting[0] != '\0' && std::strcmp(live_setting, "0") != 0;
    const bool gamepad_enabled = gamepad_allowed && !live_mode;
    const bool screenshots_enabled = std::getenv("NFSU2_SCREENSHOTS") != nullptr ||
                                     std::getenv("NFSU2_AUTO_SHOT_MS") != nullptr;
    long long auto_shot_ms = 0;
    if (screenshots_enabled) {
        if (const char* value = std::getenv("NFSU2_AUTO_SHOT_MS")) {
            auto_shot_ms = std::atoll(value);
        }
    }
    const bool pad_debug = std::getenv("NFSU2_PAD_DEBUG") != nullptr;
    const haldx::port::InputRemap remap = haldx::port::parseInputRemap(
        std::getenv("NFSU2_KEYMAP"), std::getenv("NFSU2_PADMAP"),
        std::getenv("NFSU2_PADBUTTONMAP"), std::getenv("NFSU2_LOG_KEYS") != nullptr);
    const char* profile_path_raw = std::getenv("NFSU2_ANTIMICROX_PROFILE");
    const std::string profile_path = profile_path_raw != nullptr ? profile_path_raw : "";

    std::string status;
    std::atomic<bool> done{false};
    bool running = true;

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
                } else if (dik == 0x32) { // M: toggle/switch map
                    if (kind == 2) command = 1;
                    else if (kind == 3) command = 2;
                } else if (dik == 0x0f) { // Tab: toggle/switch SMS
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
                    std::fprintf(stderr, "nfsu2-player: overlay command %d (kind=%d)\n", command,
                                 kind);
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

    HostCallbacks bridge;
    bridge.guest_key = [&](unsigned dik, bool down) { sendHostKey(dik, down); };
    bridge.pad_button = [&](unsigned bit, bool down) { setGuestPadButton(bit, down); };
    bridge.pad_state = [&](const float* axes, uint32_t buttons, int hat_x, int hat_y) {
        setGuestPad(axes, buttons, hat_x, hat_y);
    };
    bridge.pad_connected = [&](bool connected) { setGuestPadConnected(connected); };
    bridge.text = [&](const std::vector<uint32_t>& characters) { typeGuestText(characters); };
    bridge.pointer = [&](float x, float y, int phase) { setGuestPointer(x, y, phase); };
    bridge.pointer_middle = [&](float x, float y, int phase, float dx, float dy) {
        setGuestPointerMiddle(x, y, phase, dx, dy);
    };
    bridge.display_size = [&](unsigned width, unsigned height) {
        setGuestDisplaySize(width, height);
    };
    bridge.focus_lost = [&]() { clearGuestInput(); };
    bridge.quit = [&]() { running = false; };

    haldx::player::Sdl3HostCallbacks callbacks;
    callbacks.user = &bridge;
    callbacks.on_display_size = on_display_size;
    callbacks.on_guest_key = on_guest_key;
    callbacks.on_pad_button = on_pad_button;
    callbacks.on_pad_state = on_pad_state;
    callbacks.on_pad_connected = on_pad_connected;
    callbacks.on_text = on_text;
    callbacks.on_pointer = on_pointer;
    callbacks.on_pointer_middle = on_pointer_middle;
    callbacks.on_focus_lost = on_focus_lost;
    callbacks.on_quit = on_quit;

    haldx::player::Sdl3HostConfig host_config;
    host_config.window_title = "Need for Speed: Underground 2 - haldx";
    host_config.width = 1280;
    host_config.height = 720;
    host_config.gamepad_enabled = gamepad_enabled;
    host_config.antimicrox_live = live_mode;
    host_config.pad_debug = pad_debug;
    host_config.screenshots_enabled = screenshots_enabled;
    host_config.auto_screenshot_ms = auto_shot_ms;
    host_config.antimicrox_profile_path = profile_path;
    host_config.remap = remap;

    haldx::player::Sdl3Host host;
    std::string host_error;
    if (!host.init(host_config, callbacks, host_error)) {
        std::fprintf(stderr, "nfsu2-player: %s\n", host_error.c_str());
        return 1;
    }
    // Have the game create its D3D9 backbuffer at 16:9 (the window's size)
    // instead of its 4:3 desktop default, so the widescreen FOV/HUD hooks and
    // the presentation cover the same aspect and nothing is stretched.
    setGuestResolution(1280, 720);
    if (!remap.pad.empty()) {
        // The user asked for pad buttons; advertise the virtual pad so the game
        // accepts them (Android touch overlay does the same).
        setGuestPadConnected(true);
    }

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
    struct FastKey {
        unsigned scan;
        long long hold_ms;
    };
    std::vector<FastKey> fast_keys;
    const bool fast_start = std::getenv("NFSU2_FAST_START") != nullptr;
    if (fast_start) {
        const char* recipe = std::getenv("NFSU2_FAST_START_KEYS");
        // Default: the user's career walk — Enter (title), Enter (profile
        // load), Left + Enter + Enter (into the career / open world).
        std::string remaining = recipe != nullptr ? std::string(recipe) : std::string("1c,1c,cb,1c,1c");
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

    while (running) {
        const long long elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                         std::chrono::steady_clock::now() - started)
                                         .count();
        host.poll(elapsed_ms);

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

        if (inject_name && !name_injected && elapsed_ms > name_inject_ms) {
            typeGuestText({0x50, 0x6c, 0x61, 0x79, 0x65, 0x72});
            setGuestKey(0x1C, true);
            setGuestKey(0x1C, false);
            name_injected = true;
            std::fprintf(stderr, "nfsu2-player: synthetic profile name\n");
        } else if (!inject_name && std::getenv("NFSU2_SYNTHETIC_KEYS") && key_count < 12 &&
                   std::chrono::steady_clock::now() - started >
                       std::chrono::seconds(5 * (key_count + 1))) {
            const unsigned key = (key_count % 2 == 0) ? 0x1C : 0x01; // Enter, Escape
            setGuestKey(key, true);
            setGuestKey(key, false);
            ++key_count;
            std::fprintf(stderr, "nfsu2-player: synthetic key %u (%d)\n", key, key_count);
        }

        if (std::getenv("NFSU2_INPUT_ACTIVATE") && !windowActivationPosted &&
            elapsed_ms > 15000) {
            windowActivationPosted = true;
            guest_post_window_activation();
        }

        if (fast_start) {
            const unsigned epoch = inputMapEpoch.load(std::memory_order_relaxed);
            if (epoch != fast_epoch_seen) {
                const unsigned phase = inputMapPhase.load(std::memory_order_relaxed);
                const bool frontend = phase == 2;
                fast_epoch_seen = epoch;
                if (phase == 3 && fast_step < fast_keys.size()) {
                    // Reaching the driving map means the boot menu sequence is
                    // over. Drop any unused recipe steps so opening pause (which
                    // installs a frontend action map again) cannot inject stale
                    // Enter/arrow keys into the pause/garage menu.
                    fast_step = fast_keys.size();
                    std::fprintf(stderr,
                                 "nfsu2-player: fast-start recipe stopped at driving map\n");
                } else if (frontend && fast_step < fast_keys.size()) {
                    const FastKey& key = fast_keys[fast_step];
                    host.scheduleKey(elapsed_ms + 1500, key.scan, key.hold_ms);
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
                            std::fprintf(stderr, "nfsu2-player: hot command queued: %s\n",
                                         entry.c_str());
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
                                std::fprintf(stderr,
                                             "nfsu2-player: key-control screen activate %d\n",
                                             screen_index);
                            } else {
                                std::fprintf(stderr,
                                             "nfsu2-player: key-control screen index out of range: %s\n",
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
                        long long hold = 120;
                        long long delay = 0;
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
                            host.scheduleKey(elapsed_ms + delay, scan, hold);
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
            logGuestStopped(status);
            reported = true;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    requestGuestRuntimeStop();
    if (guest.joinable()) {
        guest.join();
    }
    host.shutdown();

    if (!reported) {
        logGuestStopped(status);
    }
    return 0;
}
