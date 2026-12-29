// SPDX-License-Identifier: MIT
// NFSU2 GameProfile: game facts and policy hooks consumed by generic haldx
// HLE modules. Keep only the profile here; generic mechanisms stay in haldx.
#pragma once

#include <cstdint>
#include <string>

void configureNfsu2GameProfile(const std::string& host_game_root);

struct NfsFileReadStats {
    uint64_t bytes = 0;
    uint64_t reads = 0;
    uint64_t opens = 0;
    uint64_t read_ns = 0;
    uint64_t open_ns = 0;
};
NfsFileReadStats nfsFileReadStats();
