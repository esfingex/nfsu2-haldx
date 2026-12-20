// SPDX-License-Identifier: MIT
// Linux runtime policy: 5-minute boot watchdog, 60 s stall watchdog, no ADPF.
inline std::chrono::steady_clock::time_point platformBootDeadline(){
    return std::chrono::steady_clock::now()+std::chrono::minutes(5);
}
inline int64_t platformStallLimitMs(){ return 60000; }
inline void platformAdpfInit(unsigned /*targetFps*/) {}
inline void platformAdpfBeginFrame() {}
inline void platformAdpfEndFrame() {}
