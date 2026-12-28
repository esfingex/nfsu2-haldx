// SPDX-License-Identifier: MIT
// Custom FLAC playlist mod. Tracks are decoded by a worker thread and played
// through the same PCM mixer as the game's DirectSound voices.
#pragma once

#include <cstdint>
#include <string>

namespace nfsu2 {

struct MusicConfig {
    std::string directory;
    float volume = 0.8f;
    bool loop = true;
    bool shuffle = false;
    bool map_soundtrack = true;
};

void musicModStart(const MusicConfig& config);
void musicModShutdown();
void musicModTick(uint32_t flow = 0xffffffffu);

} // namespace nfsu2
