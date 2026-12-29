// SPDX-License-Identifier: MIT
#include "tpf.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <limits>
#include <zlib.h>

namespace nfsu2 {
namespace {

constexpr uint8_t kPassword[42] = {
    0x73, 0x2A, 0x63, 0x7D, 0x5F, 0x0A, 0xA6, 0xBD, 0x7D, 0x65, 0x7E, 0x67, 0x61, 0x2A,
    0x7F, 0x7F, 0x74, 0x61, 0x67, 0x5B, 0x60, 0x70, 0x45, 0x74, 0x5C, 0x22, 0x74, 0x5D,
    0x6E, 0x6A, 0x73, 0x41, 0x77, 0x6E, 0x46, 0x47, 0x77, 0x49, 0x0C, 0x4B, 0x46, 0x6F,
};

uint32_t crcTableEntry(uint32_t index) {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> result{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t value = i;
            for (int bit = 0; bit < 8; ++bit)
                value = (value & 1u) ? (0xEDB88320u ^ (value >> 1)) : (value >> 1);
            result[i] = value;
        }
        return result;
    }();
    return table[index & 0xFFu];
}

void unmaskAt(const uint8_t* input, uint8_t* output, size_t bytes, uint64_t file_offset) {
    const uint8_t mask[4] = {0xA4, 0x3F, 0xA4, 0x3F};
    for (size_t i = 0; i < bytes; ++i)
        output[i] = input[i] ^ mask[(file_offset + i) & 3u];
}

uint16_t le16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (uint16_t(p[1]) << 8));
}
uint32_t le32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
int32_t le32s(const uint8_t* p) {
    return static_cast<int32_t>(le32(p));
}

uint32_t parseNameHash(const std::string& name) {
    const std::string stem = name.substr(0, name.find_last_of('.'));
    size_t start = std::string::npos;
    size_t at = stem.rfind("_0x");
    if (at == std::string::npos)
        at = stem.rfind("_0X");
    if (at != std::string::npos) {
        start = at + 3;
    } else {
        at = stem.rfind("0x");
        if (at == std::string::npos)
            at = stem.rfind("0X");
        if (at != std::string::npos)
            start = at + 2;
    }
    if (start == std::string::npos || start > stem.size())
        return 0;
    const std::string digits = stem.substr(start);
    if (digits.size() < 8)
        return 0;
    uint32_t value = 0;
    for (int i = 0; i < 8; ++i) {
        const unsigned char c = static_cast<unsigned char>(digits[static_cast<size_t>(i)]);
        uint32_t nibble = 0;
        if (c >= '0' && c <= '9')
            nibble = c - '0';
        else if (c >= 'a' && c <= 'f')
            nibble = 10 + (c - 'a');
        else if (c >= 'A' && c <= 'F')
            nibble = 10 + (c - 'A');
        else
            return 0;
        value = (value << 4) | nibble;
    }
    return value;
}

std::string lowerCopy(std::string value) {
    for (char& c : value)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return value;
}

struct ZipCrypto {
    uint32_t key0 = 0x12345678u;
    uint32_t key1 = 0x23456789u;
    uint32_t key2 = 0x34567890u;

    void update(uint8_t byte) {
        key0 = crcTableEntry((key0 ^ byte) & 0xFFu) ^ (key0 >> 8);
        key1 = (key1 + (key0 & 0xFFu)) * 134775813u + 1u;
        key2 = crcTableEntry((key2 ^ (key1 >> 24)) & 0xFFu) ^ (key2 >> 8);
    }
    uint8_t decryptByte(uint8_t encrypted) {
        const uint16_t temp = static_cast<uint16_t>((key2 | 2u) & 0xFFFFu);
        const uint8_t plain = encrypted ^ static_cast<uint8_t>((temp * (temp ^ 1u)) >> 8);
        update(plain);
        return plain;
    }
};

bool readAt(FILE* file, uint64_t offset, size_t bytes, std::vector<uint8_t>& out) {
    out.resize(bytes);
    if (!bytes)
        return true;
    if (fseeko(file, static_cast<off_t>(offset), SEEK_SET) != 0)
        return false;
    return std::fread(out.data(), 1, bytes, file) == bytes;
}

bool readUnmasked(FILE* file, uint64_t offset, size_t bytes, std::vector<uint8_t>& out) {
    std::vector<uint8_t> raw;
    if (!readAt(file, offset, bytes, raw))
        return false;
    out.resize(bytes);
    unmaskAt(raw.data(), out.data(), bytes, offset);
    return true;
}

uint8_t channelFromMask(uint32_t value, uint32_t mask) {
    if (!mask)
        return 0;
    int shift = 0;
    while (((mask >> shift) & 1u) == 0u && shift < 32)
        ++shift;
    const uint32_t shifted = mask >> shift;
    uint32_t bits = 0;
    while (((shifted >> bits) & 1u) != 0u && bits < 32)
        ++bits;
    if (!bits)
        return 0;
    const uint32_t channel = (value & mask) >> shift;
    const uint32_t maximum = bits >= 32 ? 0xFFFFFFFFu : ((1u << bits) - 1u);
    return static_cast<uint8_t>((uint64_t(channel) * 255u + maximum / 2u) / maximum);
}

bool decodeBmp(const std::vector<uint8_t>& bytes, std::vector<uint8_t>& bgra, uint32_t& width,
               uint32_t& height, std::string& error) {
    if (bytes.size() < 54 || bytes[0] != 'B' || bytes[1] != 'M') {
        error = "not a BMP";
        return false;
    }
    const uint32_t data_offset = le32(bytes.data() + 10);
    const uint32_t dib_size = le32(bytes.data() + 14);
    if (dib_size < 40) {
        error = "unsupported BMP header";
        return false;
    }
    const int32_t raw_width = le32s(bytes.data() + 18);
    const int32_t raw_height = le32s(bytes.data() + 22);
    const uint16_t bpp = le16(bytes.data() + 28);
    const uint32_t compression = le32(bytes.data() + 30);
    if (raw_width <= 0 || raw_height == 0 || raw_width > 16384 || std::abs(raw_height) > 16384 ||
        (bpp != 24 && bpp != 32) || (compression != 0 && compression != 3)) {
        error = "unsupported BMP format";
        return false;
    }
    width = static_cast<uint32_t>(raw_width);
    height = static_cast<uint32_t>(std::abs(raw_height));
    const bool top_down = raw_height < 0;
    const size_t source_stride = ((size_t(width) * bpp + 31u) / 32u) * 4u;
    if (data_offset > bytes.size() || source_stride > bytes.size() ||
        size_t(height) > (bytes.size() - data_offset) / source_stride) {
        error = "truncated BMP";
        return false;
    }
    bgra.assign(size_t(width) * height * 4u, 0xFFu);
    bool saw_alpha = false;
    for (uint32_t y = 0; y < height; ++y) {
        const uint32_t src_y = top_down ? y : (height - 1u - y);
        const uint8_t* src = bytes.data() + data_offset + size_t(src_y) * source_stride;
        uint8_t* dst = bgra.data() + size_t(y) * width * 4u;
        for (uint32_t x = 0; x < width; ++x) {
            dst[x * 4u + 0u] = src[x * (bpp / 8u) + 0u];
            dst[x * 4u + 1u] = src[x * (bpp / 8u) + 1u];
            dst[x * 4u + 2u] = src[x * (bpp / 8u) + 2u];
            const uint8_t alpha = bpp == 32 ? src[x * 4u + 3u] : 0xFFu;
            dst[x * 4u + 3u] = alpha;
            if (bpp == 32 && alpha != 0)
                saw_alpha = true;
        }
    }
    if (bpp == 32 && !saw_alpha) {
        for (size_t i = 3; i < bgra.size(); i += 4)
            bgra[i] = 0xFFu;
    }
    return true;
}

void decodeDxtColorBlock(const uint8_t* block, uint32_t palette[4], bool allowTransparent) {
    const uint16_t c0 = le16(block);
    const uint16_t c1 = le16(block + 2);
    auto expand = [](uint16_t color, uint8_t& r, uint8_t& g, uint8_t& b) {
        const uint32_t rv = (color >> 11) & 0x1Fu;
        const uint32_t gv = (color >> 5) & 0x3Fu;
        const uint32_t bv = color & 0x1Fu;
        r = static_cast<uint8_t>((rv << 3) | (rv >> 2));
        g = static_cast<uint8_t>((gv << 2) | (gv >> 4));
        b = static_cast<uint8_t>((bv << 3) | (bv >> 2));
    };
    uint8_t r[4], g[4], b[4], a[4] = {255, 255, 255, 255};
    expand(c0, r[0], g[0], b[0]);
    expand(c1, r[1], g[1], b[1]);
    if (c0 > c1 || !allowTransparent) {
        r[2] = static_cast<uint8_t>((2 * r[0] + r[1] + 1) / 3);
        g[2] = static_cast<uint8_t>((2 * g[0] + g[1] + 1) / 3);
        b[2] = static_cast<uint8_t>((2 * b[0] + b[1] + 1) / 3);
        r[3] = static_cast<uint8_t>((r[0] + 2 * r[1] + 1) / 3);
        g[3] = static_cast<uint8_t>((g[0] + 2 * g[1] + 1) / 3);
        b[3] = static_cast<uint8_t>((b[0] + 2 * b[1] + 1) / 3);
    } else {
        r[2] = static_cast<uint8_t>((r[0] + r[1]) / 2);
        g[2] = static_cast<uint8_t>((g[0] + g[1]) / 2);
        b[2] = static_cast<uint8_t>((b[0] + b[1]) / 2);
        r[3] = g[3] = b[3] = 0;
        a[3] = 0;
    }
    for (int i = 0; i < 4; ++i)
        palette[i] = uint32_t(b[i]) | (uint32_t(g[i]) << 8) | (uint32_t(r[i]) << 16) |
                     (uint32_t(a[i]) << 24);
}

bool decodeDds(const std::vector<uint8_t>& bytes, std::vector<uint8_t>& bgra, uint32_t& width,
               uint32_t& height, std::string& error) {
    if (bytes.size() < 128 || std::memcmp(bytes.data(), "DDS ", 4) != 0) {
        error = "not a DDS";
        return false;
    }
    height = le32(bytes.data() + 12);
    width = le32(bytes.data() + 16);
    if (!width || !height || width > 16384 || height > 16384) {
        error = "invalid DDS dimensions";
        return false;
    }
    const uint32_t pf_flags = le32(bytes.data() + 80);
    const uint32_t fourcc = le32(bytes.data() + 84);
    const uint32_t bit_count = le32(bytes.data() + 88);
    uint32_t rmask = le32(bytes.data() + 92);
    uint32_t gmask = le32(bytes.data() + 96);
    uint32_t bmask = le32(bytes.data() + 100);
    const uint32_t amask = le32(bytes.data() + 104);
    const uint8_t* pixels = bytes.data() + 128;
    const size_t available = bytes.size() - 128;
    bgra.assign(size_t(width) * height * 4u, 0xFFu);

    if (pf_flags & 0x4u) {
        const uint32_t bw = (width + 3u) / 4u, bh = (height + 3u) / 4u;
        const size_t block_size = fourcc == 0x31545844u ? 8u : 16u;
        if (fourcc != 0x31545844u && fourcc != 0x33545844u && fourcc != 0x35545844u) {
            error = "unsupported DDS compression";
            return false;
        }
        if (available < size_t(bw) * bh * block_size) {
            error = "truncated DDS";
            return false;
        }
        for (uint32_t by = 0; by < bh; ++by) {
            for (uint32_t bx = 0; bx < bw; ++bx) {
                const uint8_t* block = pixels + (size_t(by) * bw + bx) * block_size;
                const uint8_t* color_block = block;
                uint8_t alpha[16];
                for (uint8_t& a : alpha)
                    a = 255;
                if (fourcc == 0x33545844u) {
                    const uint64_t alpha_bits =
                        uint64_t(le32(block)) | (uint64_t(le32(block + 4)) << 32);
                    for (int i = 0; i < 16; ++i) {
                        const uint32_t value =
                            static_cast<uint32_t>((alpha_bits >> (i * 4)) & 0xFu);
                        alpha[i] = static_cast<uint8_t>(value * 17u);
                    }
                    color_block = block + 8;
                } else if (fourcc == 0x35545844u) {
                    const uint8_t a0 = block[0], a1 = block[1];
                    uint64_t bits = 0;
                    for (int i = 0; i < 6; ++i)
                        bits |= uint64_t(block[2 + i]) << (8 * i);
                    uint8_t table[8] = {a0, a1, 0, 0, 0, 0, 0, 0};
                    if (a0 > a1) {
                        for (int i = 1; i <= 6; ++i)
                            table[i + 1] = static_cast<uint8_t>(((7 - i) * a0 + i * a1 + 3) / 7);
                    } else {
                        for (int i = 1; i <= 4; ++i)
                            table[i + 1] = static_cast<uint8_t>(((5 - i) * a0 + i * a1 + 2) / 5);
                        table[6] = 0;
                        table[7] = 255;
                    }
                    for (int i = 0; i < 16; ++i)
                        alpha[i] = table[(bits >> (3 * i)) & 7u];
                    color_block = block + 8;
                }
                uint32_t palette[4];
                decodeDxtColorBlock(color_block, palette, fourcc == 0x31545844u);
                const uint32_t indices = le32(color_block + 4);
                for (int py = 0; py < 4 && by * 4u + uint32_t(py) < height; ++py) {
                    for (int px = 0; px < 4 && bx * 4u + uint32_t(px) < width; ++px) {
                        const int pixel = py * 4 + px;
                        const uint32_t color = palette[(indices >> (2 * pixel)) & 3u];
                        const size_t out =
                            (size_t(by * 4u + uint32_t(py)) * width + bx * 4u + uint32_t(px)) * 4u;
                        bgra[out + 0u] = static_cast<uint8_t>(color & 0xFFu);
                        bgra[out + 1u] = static_cast<uint8_t>((color >> 8) & 0xFFu);
                        bgra[out + 2u] = static_cast<uint8_t>((color >> 16) & 0xFFu);
                        bgra[out + 3u] = fourcc == 0x31545844u
                                             ? static_cast<uint8_t>((color >> 24) & 0xFFu)
                                             : alpha[pixel];
                    }
                }
            }
        }
        return true;
    }

    if (!(pf_flags & 0x40u) || (bit_count != 24 && bit_count != 32)) {
        error = "unsupported DDS pixel format";
        return false;
    }
    const uint32_t bytes_per_pixel = bit_count / 8u;
    const size_t needed = size_t(width) * height * bytes_per_pixel;
    if (available < needed) {
        error = "truncated DDS";
        return false;
    }
    if (bit_count == 24 && !rmask && !gmask && !bmask) {
        rmask = 0x00FF0000u;
        gmask = 0x0000FF00u;
        bmask = 0x000000FFu;
    }
    for (size_t i = 0; i < size_t(width) * height; ++i) {
        uint32_t value = 0;
        if (bit_count == 32) {
            value = le32(pixels + i * 4u);
        } else {
            const uint8_t* p = pixels + i * 3u;
            value = uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16);
        }
        bgra[i * 4u + 0u] = channelFromMask(value, bmask);
        bgra[i * 4u + 1u] = channelFromMask(value, gmask);
        bgra[i * 4u + 2u] = channelFromMask(value, rmask);
        bgra[i * 4u + 3u] = amask ? channelFromMask(value, amask) : 255u;
    }
    return true;
}

} // namespace

uint32_t TpfArchive::texmodCrc(const uint8_t* data, size_t bytes) {
    if (!data || !bytes)
        return 0xFFFFFFFFu;
    // TexMod hashes are CRC32 with init 0xFFFFFFFF and no final xor; zlib's
    // crc32 uses init 0 and final xor, so invert the final result. zlib uses
    // slicing tables and is an order of magnitude faster than a byte loop.
    uLong crc = crc32(0L, Z_NULL, 0);
    size_t offset = 0;
    while (offset < bytes) {
        const size_t remaining = bytes - offset;
        const uInt chunk = static_cast<uInt>(remaining > 0x40000000u ? 0x40000000u : remaining);
        crc = crc32(crc, data + offset, chunk);
        offset += chunk;
    }
    return static_cast<uint32_t>(crc) ^ 0xFFFFFFFFu;
}

float TpfArchive::texmodBpp(uint32_t format) {
    switch (format) {
    case 20:
        return 3.0f; // R8G8B8
    case 21:
    case 22:
        return 4.0f; // A8R8G8B8 / X8R8G8B8
    case 23:
    case 24:
    case 25:
    case 26:
        return 2.0f; // 16-bit RGB formats
    case 27:
    case 28:
        return 1.0f;
    case 29:
        return 2.0f;
    case 30:
        return 2.0f;
    case 31:
        return 4.0f;
    case 32:
    case 33:
        return 4.0f;
    case 34:
        return 4.0f;
    case 0x31545844u:
        return 0.5f; // DXT1
    case 0x32545844u:
    case 0x33545844u:
    case 0x34545844u:
    case 0x35545844u:
        return 1.0f;
    case 60:
    case 61:
        return 2.0f; // R16F / G16R16F
    case 62:
    case 63:
    case 64:
        return 4.0f;
    default:
        return 0.5f;
    }
}

uint32_t TpfArchive::texmodTextureHash(const uint8_t* data, size_t bytes, uint32_t width,
                                       uint32_t height, uint32_t format) {
    if (!data || !width || !height)
        return 0;
    const size_t length = static_cast<size_t>(static_cast<float>(width) *
                                              static_cast<float>(height) * texmodBpp(format));
    if (!length || length > bytes)
        return 0;
    return texmodCrc(data, length);
}

bool TpfArchive::open(const std::string& path, std::string& error) {
    path_.clear();
    entries_.clear();
    by_hash_.clear();
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) {
        error = "cannot open " + path;
        return false;
    }
    if (fseeko(file, 0, SEEK_END) != 0) {
        std::fclose(file);
        error = "cannot seek " + path;
        return false;
    }
    const off_t file_size = ftello(file);
    if (file_size < 22) {
        std::fclose(file);
        error = "truncated TPF";
        return false;
    }
    const uint64_t size = static_cast<uint64_t>(file_size);
    const size_t tail_len = static_cast<size_t>(std::min<uint64_t>(size, 65557u));
    std::vector<uint8_t> tail;
    if (!readUnmasked(file, size - tail_len, tail_len, tail)) {
        std::fclose(file);
        error = "cannot read TPF tail";
        return false;
    }
    size_t eocd = std::string::npos;
    for (size_t i = tail_len; i >= 22; --i) {
        if (std::memcmp(tail.data() + i - 22, "PK\x05\x06", 4) == 0) {
            eocd = i - 22;
            break;
        }
    }
    if (eocd == std::string::npos || eocd + 22 > tail.size()) {
        std::fclose(file);
        error = "not a TexMod package (no ZIP directory)";
        return false;
    }
    const uint32_t count = le16(tail.data() + eocd + 10);
    const uint32_t cd_size = le32(tail.data() + eocd + 12);
    const uint32_t cd_offset = le32(tail.data() + eocd + 16);
    if (!count || uint64_t(cd_offset) + cd_size > size || cd_size > 64u * 1024u * 1024u) {
        std::fclose(file);
        error = "invalid TPF directory";
        return false;
    }
    std::vector<uint8_t> cd;
    if (!readUnmasked(file, cd_offset, cd_size, cd)) {
        std::fclose(file);
        error = "cannot read TPF directory";
        return false;
    }
    size_t p = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (p + 46 > cd.size() || std::memcmp(cd.data() + p, "PK\x01\x02", 4) != 0) {
            std::fclose(file);
            error = "bad TPF directory entry";
            return false;
        }
        TpfEntry entry;
        entry.flags = le16(cd.data() + p + 8);
        entry.method = le16(cd.data() + p + 10);
        entry.mtime = le16(cd.data() + p + 12);
        entry.crc = le32(cd.data() + p + 16);
        entry.compressed_size = le32(cd.data() + p + 20);
        entry.uncompressed_size = le32(cd.data() + p + 24);
        const uint16_t name_len = le16(cd.data() + p + 28);
        const uint16_t extra_len = le16(cd.data() + p + 30);
        const uint16_t comment_len = le16(cd.data() + p + 32);
        entry.local_offset = le32(cd.data() + p + 42);
        if (p + 46 + name_len > cd.size()) {
            std::fclose(file);
            error = "truncated TPF entry name";
            return false;
        }
        entry.name.assign(reinterpret_cast<const char*>(cd.data() + p + 46), name_len);
        p += 46 + name_len + extra_len + comment_len;
        if (entry.name == "texmod.def" || entry.name.size() < 5)
            continue;
        const size_t dot = entry.name.find_last_of('.');
        if (dot == std::string::npos)
            continue;
        entry.extension = lowerCopy(entry.name.substr(dot));
        if (entry.extension != ".bmp" && entry.extension != ".dds")
            continue;
        entry.hash = parseNameHash(entry.name);
        if (!entry.hash)
            continue;
        by_hash_[entry.hash] = entries_.size();
        entries_.push_back(std::move(entry));
    }
    std::fclose(file);
    if (entries_.empty()) {
        error = "TPF has no texture entries";
        return false;
    }
    path_ = path;
    return true;
}

bool TpfArchive::hasHash(uint32_t hash) const {
    return by_hash_.find(hash) != by_hash_.end();
}

std::vector<uint32_t> TpfArchive::textureHashes() const {
    std::vector<uint32_t> hashes;
    hashes.reserve(entries_.size());
    for (const auto& entry : entries_) {
        if (entry.hash)
            hashes.push_back(entry.hash);
    }
    return hashes;
}

bool TpfArchive::readEntry(const TpfEntry& entry, std::vector<uint8_t>& out,
                           std::string& error) const {
    FILE* file = std::fopen(path_.c_str(), "rb");
    if (!file) {
        error = "cannot reopen " + path_;
        return false;
    }
    std::vector<uint8_t> local;
    bool ok = readUnmasked(file, entry.local_offset, 30, local);
    if (!ok || local.size() < 30 || std::memcmp(local.data(), "PK\x03\x04", 4) != 0) {
        std::fclose(file);
        error = "bad TPF local header";
        return false;
    }
    const uint64_t data_offset =
        uint64_t(entry.local_offset) + 30u + le16(local.data() + 26) + le16(local.data() + 28);
    std::vector<uint8_t> body;
    ok = readUnmasked(file, data_offset, entry.compressed_size, body);
    std::fclose(file);
    if (!ok) {
        error = "truncated TPF entry " + entry.name;
        return false;
    }
    if (entry.flags & 1u) {
        if (body.size() < 12) {
            error = "short encrypted TPF entry";
            return false;
        }
        ZipCrypto crypto;
        for (const uint8_t byte : kPassword)
            crypto.update(byte);
        for (uint8_t& byte : body)
            byte = crypto.decryptByte(byte);
        const uint8_t check = (entry.flags & 8u) ? static_cast<uint8_t>(entry.mtime >> 8)
                                                 : static_cast<uint8_t>(entry.crc >> 24);
        if (body[11] != check) {
            error = "wrong TPF password";
            return false;
        }
        body.erase(body.begin(), body.begin() + 12);
    }
    if (entry.method == 0) {
        out = std::move(body);
    } else if (entry.method == 8) {
        if (entry.uncompressed_size > 512u * 1024u * 1024u) {
            error = "TPF entry too large";
            return false;
        }
        out.resize(entry.uncompressed_size);
        z_stream stream{};
        stream.next_in = body.data();
        stream.avail_in = static_cast<uInt>(body.size());
        stream.next_out = out.data();
        stream.avail_out = static_cast<uInt>(out.size());
        if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) {
            error = "zlib init failed";
            return false;
        }
        const int result = inflate(&stream, Z_FINISH);
        const uLong total = stream.total_out;
        inflateEnd(&stream);
        if (result != Z_STREAM_END || total != entry.uncompressed_size) {
            error = "TPF inflate failed";
            return false;
        }
    } else {
        error = "unsupported TPF compression";
        return false;
    }
    if (out.size() != entry.uncompressed_size ||
        crc32(0L, out.data(), static_cast<uInt>(out.size())) != entry.crc) {
        error = "TPF entry checksum mismatch";
        return false;
    }
    return true;
}

bool TpfArchive::loadHash(uint32_t hash, std::vector<uint8_t>& out, std::string& error) const {
    const auto found = by_hash_.find(hash);
    if (found == by_hash_.end()) {
        error = "texture not in TPF";
        return false;
    }
    return readEntry(entries_[found->second], out, error);
}

bool TpfArchive::decodeBgra(uint32_t hash, std::vector<uint8_t>& bgra, uint32_t& width,
                            uint32_t& height, std::string& error) const {
    const auto found = by_hash_.find(hash);
    if (found == by_hash_.end()) {
        error = "texture not in TPF";
        return false;
    }
    const TpfEntry& entry = entries_[found->second];
    std::vector<uint8_t> payload;
    if (!readEntry(entry, payload, error))
        return false;
    if (entry.extension == ".bmp")
        return decodeBmp(payload, bgra, width, height, error);
    if (entry.extension == ".dds")
        return decodeDds(payload, bgra, width, height, error);
    error = "unsupported texture entry";
    return false;
}

bool TpfArchive::decodeTexture(uint32_t hash, TpfTextureData& out, std::string& error) const {
    const auto found = by_hash_.find(hash);
    if (found == by_hash_.end()) {
        error = "texture not in TPF";
        return false;
    }
    const TpfEntry& entry = entries_[found->second];
    std::vector<uint8_t> payload;
    if (!readEntry(entry, payload, error))
        return false;
    out = TpfTextureData{};
    if (entry.extension == ".bmp") {
        if (!decodeBmp(payload, out.storage, out.width, out.height, error))
            return false;
        out.format = 21;
        out.levels.push_back({0, static_cast<uint32_t>(out.storage.size()), out.width * 4u});
        return true;
    }
    if (entry.extension != ".dds") {
        error = "unsupported texture entry";
        return false;
    }
    if (payload.size() >= 128 && std::memcmp(payload.data(), "DDS ", 4) == 0) {
        const uint32_t height = le32(payload.data() + 12);
        const uint32_t width = le32(payload.data() + 16);
        const uint32_t mip_count = std::max(1u, le32(payload.data() + 28));
        const uint32_t pf_flags = le32(payload.data() + 80);
        const uint32_t fourcc = le32(payload.data() + 84);
        const bool compressed =
            (pf_flags & 0x4u) &&
            (fourcc == 0x31545844u || fourcc == 0x33545844u || fourcc == 0x35545844u);
        if (compressed && width && height && width <= 16384 && height <= 16384 && mip_count <= 16) {
            const uint32_t block_bytes = fourcc == 0x31545844u ? 8u : 16u;
            std::vector<TpfTextureLevel> levels;
            levels.reserve(mip_count);
            size_t offset = 128;
            uint32_t level_w = width, level_h = height;
            bool valid = true;
            for (uint32_t level = 0; level < mip_count; ++level) {
                const uint32_t row_bytes = std::max(1u, (level_w + 3u) / 4u) * block_bytes;
                const uint32_t rows = std::max(1u, (level_h + 3u) / 4u);
                const uint64_t size = uint64_t(row_bytes) * rows;
                if (offset + size > payload.size()) {
                    valid = false;
                    break;
                }
                levels.push_back(
                    {static_cast<uint32_t>(offset), static_cast<uint32_t>(size), row_bytes});
                offset += static_cast<size_t>(size);
                level_w = std::max(1u, level_w / 2u);
                level_h = std::max(1u, level_h / 2u);
            }
            if (valid) {
                out.width = width;
                out.height = height;
                out.format = fourcc;
                out.compressed = true;
                out.storage = std::move(payload);
                out.levels = std::move(levels);
                return true;
            }
        }
    }
    if (!decodeDds(payload, out.storage, out.width, out.height, error))
        return false;
    out.format = 21;
    out.levels.push_back({0, static_cast<uint32_t>(out.storage.size()), out.width * 4u});
    return true;
}

} // namespace nfsu2
