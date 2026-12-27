// SPDX-License-Identifier: MIT
// Minimal FLAC decoder used by the local custom-music mod.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nfsu2 {

struct DecodedAudio {
    uint32_t sample_rate = 0;
    uint32_t frames = 0;
    // Interleaved stereo signed 16-bit PCM, native endianness.
    std::vector<uint8_t> pcm;
};

bool decodeFlacFile(const std::string& path, DecodedAudio& output, std::string& error);

} // namespace nfsu2
