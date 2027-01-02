// SPDX-License-Identifier: MIT
// NFSU2's config keys mapped onto the runtime's environment variables. The
// parser, search order and precedence live in haldx::port.
#include "player_config.h"

#include <haldx/port/config.h>
#include "guest_runtime.h"

#include <cstdlib>

namespace {

constexpr haldx::port::ConfigKey configKeys[] = {
    {"game_root", "NFSU2_GAME_ROOT"},
    {"mods_dir", "NFSU2_MODS_DIR"},
    {"language", "NFSU2_LANGUAGE"},
    {"region", "NFSU2_REGION"},
    {"skip_movies", "NFSU2_SKIP_MOVIES"},
    {"no_audio", "HALDX_NO_AUDIO"},
    {"cull", "HALDX_CULL"},
    {"sampler_clamp", "HALDX_SAMPLER_CLAMP"},
    {"guest_backbuffer", "HALDX_GUEST_BACKBUFFER"},
    {"cpu_textures", "HALDX_CPU_TEXTURES"},
    {"backbuffers", "HALDX_BACKBUFFERS"},
    {"renderer", "HALDX_RENDERER"},
    {"stall_ms", "NFSU2_STALL_MS"},
    {"type_name", "NFSU2_TYPE_NAME"},
    {"synthetic_keys", "NFSU2_SYNTHETIC_KEYS"},
    {"type_name_at", "NFSU2_TYPE_NAME_AT"},
    {"key_script", "NFSU2_KEY_SCRIPT"},
    {"fast_start", "NFSU2_FAST_START"},
    {"fast_start_keys", "NFSU2_FAST_START_KEYS"},
    {"use_rust_resources", "NFSU2_USE_RUST_RESOURCES"},
    {"keymap", "NFSU2_KEYMAP"},
    {"padmap", "NFSU2_PADMAP"},
    {"log_keys", "NFSU2_LOG_KEYS"},
    {"log_level", "HALDX_LOG_LEVEL"},
    {"telemetry", "NFSU2_TELEMETRY"},
    {"pad_debug", "NFSU2_PAD_DEBUG"},
    {"padbuttonmap", "NFSU2_PADBUTTONMAP"},
    {"gamepad", "NFSU2_GAMEPAD"},
    {"no_network", "NFSU2_NO_NETWORK"},
    {"antimicrox_profile", "NFSU2_ANTIMICROX_PROFILE"},
    {"antimicrox_live", "NFSU2_ANTIMICROX_LIVE"},
    {"auto_shot_ms", "NFSU2_AUTO_SHOT_MS"},
    {"video_driver", "SDL_VIDEODRIVER"},
    {"virtual_pad", "NFSU2_VIRTUAL_PAD"},
    {"light_streaks", "NFSU2_LIGHT_STREAKS"},
    {"light_glow", "NFSU2_LIGHT_GLOW"},
    {"overbright", "NFSU2_OVERBRIGHT"},
    {"motion_blur", "NFSU2_MOTION_BLUR"},
    {"bleach_bypass", "NFSU2_BLEACH_BYPASS"},
    {"fog", "NFSU2_FOG"},
    {"horizon_fog", "NFSU2_HORIZON_FOG"},
    {"depth_of_field", "NFSU2_DEPTH_OF_FIELD"},
    {"car_headlights", "NFSU2_CAR_HEADLIGHTS"},
    {"feng_trace", "NFSU2_FENG_TRACE"},
    {"texture_cache_mb", "NFSU2_TEXTURE_CACHE_MB"},
    {"tpf_prefetch", "NFSU2_TPF_PREFETCH"},
    {"tpf_prefetch_threads", "NFSU2_TPF_PREFETCH_THREADS"},
};

} // namespace

std::string nfsu2_apply_player_config(const char* argv0) {
    const haldx::port::ConfigOptions options{
        "NFSU2_CONFIG",
        "nfsu2-player.conf",
        "nfsu2-haldx",
    };
    return haldx::port::applyConfig(argv0, configKeys,
                                    sizeof(configKeys) / sizeof(configKeys[0]),
                                    options);
}

std::string nfsu2_prepare_player_environment(const char* argv0) {
    std::string path = nfsu2_apply_player_config(argv0);
    if (const char* language = std::getenv("NFSU2_LANGUAGE")) {
        setGuestLanguage(language);
    }
    return path;
}
