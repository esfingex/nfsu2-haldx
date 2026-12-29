// SPDX-License-Identifier: MIT
// Game-specific mod discovery and native texture replacement.
#pragma once

#include <cstdint>
#include <string>

namespace nfsu2 {

void modsInit(const std::string& game_root);
void modsTick(uint32_t flow = 0xffffffffu);
void modsShutdown();
bool modsResolveFile(const std::string& relative_lower, std::string& host_path);
bool modsNo2RegenEnabled();
float modsNo2RegenRate();
int modsRubberbandMode(); // 0 original, 1 no boost behind, 2 off
bool modsUniqueVisualsEnabled();
bool modsFeLightsEnabled();
bool modsDragSteeringEnabled();

struct ModPerfStats {
    uint64_t texture_callbacks = 0;
    uint64_t texture_callback_ns = 0;
    uint64_t texture_hash_ns = 0;
    uint64_t texture_decodes = 0;
    uint64_t texture_decode_ns = 0;
    uint64_t cache_hits = 0;
    uint64_t cache_misses = 0;
    uint64_t cache_evictions = 0;
    uint64_t cache_entries = 0;
    uint64_t cache_bytes = 0;
};
ModPerfStats modsPerfStats();

} // namespace nfsu2

extern "C" void nfs_mods_tick(void);
extern "C" void nfs_mods_tick_flow(uint32_t flow);
extern "C" int nfs_mods_rubberband_mode(void);
extern "C" int nfs_mods_unique_visuals_enabled(void);
extern "C" int nfs_mods_fe_lights_enabled(void);
extern "C" int nfs_mods_drag_steering_enabled(void);
