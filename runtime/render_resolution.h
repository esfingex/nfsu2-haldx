// SPDX-License-Identifier: MIT
#pragma once
#include <array>
#include <cstdint>

struct GuestRenderMode {
    uint32_t width, height;
    uint32_t percent; // nominal scale relative to the 1280x720 base
};

// The original PC selector exposes six fixed modes; the runtime maps them to
// these standard 16:9 resolutions. Labels fit the game's existing string
// buffers (slots 0/1 are 8 bytes including NUL, slots 2..5 are 12 bytes).
inline constexpr std::array<GuestRenderMode, 6> kStandardRenderModes = {{
    { 640,  360,  50},
    { 960,  540,  75},
    {1280,  720, 100},
    {1600,  900, 125},
    {1920, 1080, 150},
    {2560, 1440, 200},
}};

inline std::array<GuestRenderMode, 6> guestRenderModesForDisplay(
    uint32_t /*displayW*/, uint32_t /*displayH*/, uint32_t initialW, uint32_t initialH,
    uint32_t& outActiveSlot, uint32_t /*windowStart*/ = 0xFFFFFFFFu) {
    outActiveSlot = 2; // 1280x720 default
    for (size_t i = 0; i < kStandardRenderModes.size(); ++i) {
        if (kStandardRenderModes[i].width == initialW && kStandardRenderModes[i].height == initialH) {
            outActiveSlot = static_cast<uint32_t>(i);
            break;
        }
    }
    return kStandardRenderModes;
}
