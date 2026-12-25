// SPDX-License-Identifier: MIT
// Game-specific mod discovery and native texture replacement.
#pragma once

#include <cstdint>
#include <string>

namespace nfsu2 {

void modsInit(const std::string& game_root);
void modsShutdown();
bool modsResolveFile(const std::string& relative_lower, std::string& host_path);
bool modsNo2RegenEnabled();
float modsNo2RegenRate();

} // namespace nfsu2
