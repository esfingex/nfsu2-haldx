// SPDX-License-Identifier: MIT
// Game-specific mod discovery and native texture replacement.
#pragma once

#include <cstdint>
#include <string>

namespace nfsu2 {

void modsInit(const std::string& game_root);
void modsShutdown();

} // namespace nfsu2
