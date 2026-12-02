// SPDX-License-Identifier: MIT
// Non-Android ADPF stub: the Linux player does not talk to PowerHAL.
#include "adpf_manager.h"

extern "C" {
void nfs_adpf_init(int /*target_fps*/) {}
void nfs_adpf_begin_frame(void) {}
void nfs_adpf_end_frame(void) {}
void nfs_adpf_destroy(void) {}
}
