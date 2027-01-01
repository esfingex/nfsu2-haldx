// SPDX-License-Identifier: MIT
// Threshold tests for the guest performance-window profiler triggers.
#include "perf_window.h"

int main() {
    using nfsu2::PerfWindowMetrics;
    using nfsu2::perfWindowHasSpike;
    using nfsu2::perfWindowIsSlow;

    PerfWindowMetrics healthy{8.33, 120.0, 29.5, 2, 0};
    if (perfWindowHasSpike(healthy) || perfWindowIsSlow(healthy))
        return 1;

    PerfWindowMetrics slowAverage{20.5, 48.8, 45.0, 120, 10};
    if (perfWindowHasSpike(slowAverage) || !perfWindowIsSlow(slowAverage))
        return 2;

    PerfWindowMetrics slowByFps{19.5, 49.9, 30.0, 90, 0};
    if (perfWindowHasSpike(slowByFps) || !perfWindowIsSlow(slowByFps))
        return 3;

    PerfWindowMetrics averageBoundary{20.0, 50.0, 30.0, 100, 0};
    if (perfWindowHasSpike(averageBoundary) || perfWindowIsSlow(averageBoundary))
        return 4;

    PerfWindowMetrics spikeBoundary{10.0, 100.0, 200.0, 3, 1};
    if (!perfWindowHasSpike(spikeBoundary) || perfWindowIsSlow(spikeBoundary))
        return 5;

    PerfWindowMetrics spikeInsideSlow{35.0, 28.6, 350.0, 100, 80};
    if (!perfWindowHasSpike(spikeInsideSlow) || !perfWindowIsSlow(spikeInsideSlow))
        return 6;

    return 0;
}
