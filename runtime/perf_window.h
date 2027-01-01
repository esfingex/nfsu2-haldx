// SPDX-License-Identifier: MIT
// Thresholds for the lightweight frame-window telemetry in guest_runtime.
#pragma once

namespace nfsu2 {

struct PerfWindowMetrics {
    double avg_ms = 0.0;
    double fps = 0.0;
    double max_ms = 0.0;
    unsigned slow16 = 0;
    unsigned slow33 = 0;
};

inline bool perfWindowHasSpike(const PerfWindowMetrics& metrics) {
    return metrics.max_ms >= 200.0;
}

// Slow windows cover sustained low FPS even without a >200 ms spike.
inline bool perfWindowIsSlow(const PerfWindowMetrics& metrics) {
    return metrics.avg_ms > 20.0 || metrics.fps < 50.0;
}

} // namespace nfsu2
