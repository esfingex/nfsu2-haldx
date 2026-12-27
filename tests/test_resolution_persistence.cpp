// SPDX-License-Identifier: MIT
// Unit tests for persisted render-resolution selection.
#include "resolution_persistence.h"
#include "render_resolution.h"

#include <cstdio>
#include <cstring>

namespace {
int failures = 0;
void check(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}
} // namespace

int main() {
    const uint8_t slot4[4] = {4, 0, 0, 0};
    const uint8_t slot5[4] = {5, 0, 0, 0};
    const uint8_t slot6[4] = {6, 0, 0, 0};
    const uint8_t truncated[2] = {4, 0};
    check(resolutionSlotFromBytes(nullptr, 0, 2, 6) == 2, "missing value keeps fallback");
    check(resolutionSlotFromBytes(truncated, sizeof truncated, 2, 6) == 2,
          "truncated value keeps fallback");
    check(resolutionSlotFromBytes(slot4, sizeof slot4, 2, 6) == 4,
          "saved 1920x1080 slot restored");
    check(resolutionSlotFromBytes(slot5, sizeof slot5, 2, 6) == 5,
          "saved 2560x1440 slot restored");
    check(resolutionSlotFromBytes(slot6, sizeof slot6, 2, 6) == 2,
          "out-of-range slot clipped to fallback");
    uint32_t active = 99;
    const auto modes = guestRenderModesForDisplay(1920, 1080, 1280, 720, active);
    check(active == 2 && modes.size() == 6, "default host backbuffer maps to 1280x720 slot");
    check(modes[4].width == 1920 && modes[4].height == 1080, "slot 4 is 1920x1080");
    check(modes[5].width == 2560 && modes[5].height == 1440, "slot 5 is 2560x1440");
    if (failures) return 1;
    std::printf("resolution_persistence: all checks passed\n");
    return 0;
}
