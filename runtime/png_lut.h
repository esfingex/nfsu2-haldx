// SPDX-License-Identifier: MIT
// Minimal PNG loader for 8-bit RGB/RGBA 2D-strip colour LUTs.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nfsu2 {

bool loadPngLut(const std::string& path, std::vector<uint8_t>& bgra, uint32_t& width,
                uint32_t& height, std::string& error);

} // namespace nfsu2
