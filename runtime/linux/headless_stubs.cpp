// SPDX-License-Identifier: MIT
// Headless stubs for symbols the Android/Windows hosts provide from their
// platform layers.
#include <cstdint>
#include <cstring>

void notifyHaltToHost(const char* /*message*/) {}

extern "C" void recomp_hook(uint32_t /*va*/) {}

extern "C" void nfs_simd_stream_copy(uint8_t* dst, const uint8_t* src, size_t bytes) {
    std::memcpy(dst, src, bytes);
}
