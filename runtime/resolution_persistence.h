// SPDX-License-Identifier: MIT
#pragma once
#include <cstddef>
#include <cstdint>

// The game stores g_racingresolution as a little-endian DWORD slot index.
// Restore it only when it points at one of the selector's rows; anything
// else (missing value, truncated data, old/out-of-range value) falls back to
// the slot matching the host's requested backbuffer.
inline uint32_t resolutionSlotFromBytes(const uint8_t* bytes, size_t size,
                                        uint32_t fallback, uint32_t slots) {
    if (bytes == nullptr || size < 4 || slots == 0) {
        return fallback;
    }
    const uint32_t slot = static_cast<uint32_t>(bytes[0]) |
                          (static_cast<uint32_t>(bytes[1]) << 8) |
                          (static_cast<uint32_t>(bytes[2]) << 16) |
                          (static_cast<uint32_t>(bytes[3]) << 24);
    return slot < slots ? slot : fallback;
}
