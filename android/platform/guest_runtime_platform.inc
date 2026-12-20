// SPDX-License-Identifier: MIT
// Android runtime policy: interactive lifecycle (no boot timeout), 4 s stall
// watchdog and Android Dynamic Performance Framework hints.
#include "adpf_manager.h"
inline std::chrono::steady_clock::time_point platformBootDeadline(){
    return std::chrono::steady_clock::time_point::max();
}
inline int64_t platformStallLimitMs(){ return 4000; }
inline void platformAdpfInit(unsigned targetFps){
    nfs_adpf_init(targetFps > 0 ? int(targetFps) : 120);
}
inline void platformAdpfBeginFrame(){ nfs_adpf_begin_frame(); }
inline void platformAdpfEndFrame(){ nfs_adpf_end_frame(); }
