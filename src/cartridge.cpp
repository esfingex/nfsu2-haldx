// SPDX-License-Identifier: MIT
#include "haldx/cartridge.h"

#include "haldx/hal.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace {

struct State {
    int ticks = 0;
    bool game_root_ok = false;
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

    const std::string root = env_game_root();
    if (root.empty()) {
        haldx_log(ctx, HALDX_LOG_WARN, "NFSU2_GAME_ROOT is not set; cartridge runs as a stub");
        return HALDX_OK;
    }

    const std::filesystem::path exe = std::filesystem::path(root) / "SPEED2.EXE";
    state->game_root_ok = std::filesystem::is_regular_file(exe);
    if (state->game_root_ok) {
        char message[512];
        std::snprintf(message, sizeof(message), "game root ready: %s", root.c_str());
        haldx_log(ctx, HALDX_LOG_INFO, message);
    } else {
        char message[512];
        std::snprintf(message, sizeof(message), "SPEED2.EXE not found under %s", root.c_str());
        haldx_log(ctx, HALDX_LOG_WARN, message);
    }
    return HALDX_OK;
}

haldx_status nfsu2_tick(void* user, haldx_ctx* ctx, double dt_seconds) {
    auto* state = static_cast<State*>(user);
    if (state->ticks % 60 == 0) {
        char message[128];
        std::snprintf(message, sizeof(message), "stub tick=%d dt=%.4f", state->ticks, dt_seconds);
        haldx_log(ctx, HALDX_LOG_DEBUG, message);
    }
    ++state->ticks;
    return HALDX_OK;
}

void nfsu2_shutdown(void* user, haldx_ctx* ctx) {
    auto* state = static_cast<State*>(user);
    char message[128];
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
