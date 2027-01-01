// SPDX-License-Identifier: MIT
// Custom FLAC playlist mod. Tracks are decoded by a worker thread and played
// through the same PCM mixer as the game's DirectSound voices.
#pragma once

#include <cstdint>
#include <string>

namespace nfsu2 {

struct MusicConfig {
    std::string directory;
    std::string game_root;
    float volume = 0.8f;
    bool loop = true;
    bool shuffle = false;
    bool map_soundtrack = true;
    bool fallback_original = true;
    bool random = false;
};

struct MusicPlayerStatus {
    bool active = false;
    bool mapped = false;
    bool random = false;
    int context = -1; // 0 FE, 1 IG, -1 when unmapped or random
    bool playing = false;
    uint32_t ready = 0;
};

void musicModStart(const MusicConfig& config);
bool musicModActive();
MusicPlayerStatus musicModStatus();
void musicModShutdown();
void musicModTick(uint32_t flow = 0xffffffffu);

} // namespace nfsu2
