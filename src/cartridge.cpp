// SPDX-License-Identifier: MIT
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "haldx/cartridge.h"
#include "haldx/hal.h"

#ifdef NFSU2_WITH_RUNTIME
#include "guest_runtime.h"
#endif
#ifdef NFSU2_INTERACTIVE_CARTRIDGE
#include <string>

std::string nfsu2_prepare_player_environment(const char* argv0);
#endif

namespace {

struct State {
    int ticks = 0;
    bool game_root_ok = false;
    bool booted = false;
    std::string game_exe;
    std::string boot_status = "stub";
};

State g_state;

const char* env_game_root() {
    const char* value = std::getenv("NFSU2_GAME_ROOT");
    return value != nullptr ? value : "";
}

haldx_status nfsu2_init(void* user, haldx_ctx* ctx) {
    auto* state = static_cast<State*>(user);
    state->ticks = 0;
    state->game_root_ok = false;
    state->booted = false;
    state->game_exe.clear();
    state->boot_status = "stub";
#ifdef NFSU2_INTERACTIVE_CARTRIDGE
    nfsu2_prepare_player_environment("nfsu2-player");
#endif

    const char* configured_root = haldx_game_root(ctx);
    std::string root = configured_root != nullptr ? configured_root : "";
    if (root.empty()) {
        root = env_game_root();
    }
    if (root.empty()) {
        haldx_log(ctx, HALDX_LOG_WARN,
                  "no game_root configured; cartridge runs as a stub");
        return HALDX_OK;
    }

    const std::filesystem::path exe = std::filesystem::path(root) / "SPEED2.EXE";
    state->game_root_ok = std::filesystem::is_regular_file(exe);
    if (!state->game_root_ok) {
        char message[512];
        std::snprintf(message, sizeof(message), "SPEED2.EXE not found under %s", root.c_str());
        haldx_log(ctx, HALDX_LOG_WARN, message);
        return HALDX_OK;
    }
    state->game_exe = exe.string();

    char message[512];
    std::snprintf(message, sizeof(message), "game root ready: %s", root.c_str());
    haldx_log(ctx, HALDX_LOG_INFO, message);
    return HALDX_OK;
}

#ifdef NFSU2_WITH_RUNTIME
void configure_headless_d3d9_environment() {
    // The cartridge tick path runs without a host window (haldx-console or
    // headless smoke tests).  DXVK Native requires an explicit WSI selection;
    // use SDL3's offscreen backend when the caller did not configure one so
    // Direct3DCreate9 initializes even without an X11/Wayland display.
    if (const char* wsi = std::getenv("DXVK_WSI_DRIVER"); wsi == nullptr || wsi[0] == '\0') {
        setenv("DXVK_WSI_DRIVER", "SDL3", 0);
    }
    if (const char* driver = std::getenv("SDL_VIDEODRIVER"); driver == nullptr || driver[0] == '\0') {
        setenv("SDL_VIDEODRIVER", "offscreen", 0);
    }
}
#endif

haldx_status nfsu2_tick(void* user, haldx_ctx* ctx, double dt_seconds) {
    auto* state = static_cast<State*>(user);
#ifdef NFSU2_WITH_RUNTIME
    if (state->game_root_ok && !state->booted) {
        state->booted = true;
        haldx_log(ctx, HALDX_LOG_INFO, "starting guest runtime (headless)...");
        configure_headless_d3d9_environment();
        state->boot_status = connectGuestRuntime(state->game_exe.c_str());
        haldx_log(ctx, HALDX_LOG_INFO, state->boot_status.c_str());
    }
#else
    if (state->game_root_ok && !state->booted) {
        state->booted = true;
        haldx_log(ctx, HALDX_LOG_WARN,
                  "guest runtime not built (NFSU2_WITH_RUNTIME=OFF); cartridge is a stub");
    }
#endif
    if (state->ticks % 60 == 0) {
        char message[160];
        std::snprintf(message, sizeof(message), "tick=%d dt=%.4f boot=%s", state->ticks, dt_seconds,
                      state->boot_status.c_str());
        haldx_log(ctx, HALDX_LOG_DEBUG, message);
    }
    ++state->ticks;
    return HALDX_OK;
}

void nfsu2_shutdown(void* user, haldx_ctx* ctx) {
    auto* state = static_cast<State*>(user);
#ifdef NFSU2_WITH_RUNTIME
    if (state->booted) {
        requestGuestRuntimeStop();
    }
#endif
    char message[160];
    std::snprintf(message, sizeof(message), "cartridge shutdown after %d ticks", state->ticks);
    haldx_log(ctx, HALDX_LOG_INFO, message);
}

constexpr haldx_cartridge_desc kDesc = {
    .struct_size = static_cast<uint32_t>(sizeof(haldx_cartridge_desc)),
    .id = "nfsu2",
    .name = "Need for Speed: Underground 2",
    .version = "0.1.0",
    .user = &g_state,
    .init = nfsu2_init,
    .tick = nfsu2_tick,
    .shutdown = nfsu2_shutdown,
};

} // namespace

extern "C" HALDX_CARTRIDGE_API const haldx_cartridge_desc* haldx_cartridge_get_desc(void) {
    return &kDesc;
}

#ifdef NFSU2_INTERACTIVE_CARTRIDGE
int nfsu2_linux_run(const char* executable);

extern "C" HALDX_CARTRIDGE_API int haldx_cartridge_run(haldx_ctx* ctx) {
    const char* configured_root = haldx_game_root(ctx);
    std::string root = configured_root != nullptr ? configured_root : "";
    if (root.empty()) {
        root = env_game_root();
    }
    if (root.empty()) {
        haldx_log(ctx, HALDX_LOG_ERROR, "no game_root configured for interactive run");
        return 2;
    }
    const std::filesystem::path exe = std::filesystem::path(root) / "SPEED2.EXE";
    if (!std::filesystem::is_regular_file(exe)) {
        haldx_log(ctx, HALDX_LOG_ERROR, "SPEED2.EXE not found for interactive run");
        return 2;
    }
    return nfsu2_linux_run(exe.string().c_str());
}
#endif
