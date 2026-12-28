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

struct FlacMetadata {
    std::string title;
    std::string artist;
    std::string album;
    std::string track_number;
    uint32_t sample_rate = 0;
    uint32_t channels = 0;
    uint32_t bits_per_sample = 0;
};

bool readFlacMetadata(const std::string& path, FlacMetadata& metadata, std::string& error);
bool decodeFlacFile(const std::string& path, DecodedAudio& output, std::string& error);

} // namespace nfsu2
