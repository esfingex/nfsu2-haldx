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

} // namespace nfsu2

extern "C" void nfs_mods_tick(void);
extern "C" void nfs_mods_tick_flow(uint32_t flow);
extern "C" int nfs_mods_rubberband_mode(void);
extern "C" int nfs_mods_unique_visuals_enabled(void);
extern "C" int nfs_mods_fe_lights_enabled(void);
extern "C" int nfs_mods_drag_steering_enabled(void);
