// SPDX-License-Identifier: MIT
// TexMod .tpf packages (texture mods) for the cartridge mod manager.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace nfsu2 {

struct TpfEntry {
    uint32_t hash = 0;
    std::string name;
    std::string extension;
    uint16_t flags = 0;
    uint16_t method = 0;
    uint16_t mtime = 0;
    uint32_t crc = 0;
    uint32_t compressed_size = 0;
    uint32_t uncompressed_size = 0;
    uint32_t local_offset = 0;
};

struct TpfTextureLevel {
    uint32_t offset = 0;
    uint32_t size = 0;
    uint32_t pitch = 0;
};

struct TpfTextureData {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t format = 0; // 21 = A8R8G8B8 BGRA8, or D3DFMT_DXT1/3/5
    bool compressed = false;
    std::vector<uint8_t> storage;
    std::vector<TpfTextureLevel> levels;
};

class TpfArchive {
public:
    bool open(const std::string& path, std::string& error);
    bool empty() const {
        return entries_.empty();
    }
    size_t entryCount() const {
        return entries_.size();
    }
    bool hasHash(uint32_t hash) const;
    std::vector<uint32_t> textureHashes() const;
    bool loadHash(uint32_t hash, std::vector<uint8_t>& out, std::string& error) const;
    bool decodeBgra(uint32_t hash, std::vector<uint8_t>& bgra, uint32_t& width, uint32_t& height,
                    std::string& error) const;
    bool decodeTexture(uint32_t hash, TpfTextureData& out, std::string& error) const;

    static uint32_t texmodCrc(const uint8_t* data, size_t bytes);
    static float texmodBpp(uint32_t format);
    static uint32_t texmodTextureHash(const uint8_t* data, size_t bytes, uint32_t width,
                                      uint32_t height, uint32_t format);

private:
    std::string path_;
    std::vector<TpfEntry> entries_;
    std::unordered_map<uint32_t, size_t> by_hash_;

    bool readEntry(const TpfEntry& entry, std::vector<uint8_t>& out, std::string& error) const;
};

} // namespace nfsu2
