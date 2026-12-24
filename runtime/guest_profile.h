// SPDX-License-Identifier: MIT
// NFSU2 GameProfile: game facts and policy hooks consumed by generic haldx
// HLE modules. Keep only the profile here; generic mechanisms stay in haldx.
#pragma once

#include <string>

void configureNfsu2GameProfile(const std::string& host_game_root);
