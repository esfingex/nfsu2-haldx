// SPDX-License-Identifier: MIT
#include "png_lut.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>
#include <zlib.h>

namespace nfsu2 {
namespace {

uint32_t be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) |
           uint32_t(p[3]);
}

uint8_t paeth(uint8_t a, uint8_t b, uint8_t c) {
    const int p = int(a) + int(b) - int(c);
    const int pa = p >= int(a) ? p - int(a) : int(a) - p;
    const int pb = p >= int(b) ? p - int(b) : int(b) - p;
    const int pc = p >= int(c) ? p - int(c) : int(c) - p;
    if (pa <= pb && pa <= pc)
        return a;
    if (pb <= pc)
        return b;
    return c;
}

} // namespace

bool loadPngLut(const std::string& path, std::vector<uint8_t>& bgra, uint32_t& width,
                uint32_t& height, std::string& error) {
    bgra.clear();
    width = 0;
    height = 0;
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) {
        error = "cannot open LUT PNG";
        return false;
    }
    if (std::fseek(file, 0, SEEK_END) != 0) {
        std::fclose(file);
        error = "cannot seek LUT PNG";
        return false;
    }
    const long length = std::ftell(file);
    if (length < 8) {
        std::fclose(file);
        error = "LUT PNG too small";
        return false;
    }
    std::vector<uint8_t> data(static_cast<size_t>(length));
    std::rewind(file);
    const bool read_ok = std::fread(data.data(), 1, data.size(), file) == data.size();
    std::fclose(file);
    if (!read_ok) {
        error = "cannot read LUT PNG";
        return false;
    }
    static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    if (std::memcmp(data.data(), signature, 8) != 0) {
        error = "not a PNG file";
        return false;
    }

    uint32_t w = 0, h = 0;
    int color_type = 0;
    std::vector<uint8_t> idat;
    size_t offset = 8;
    while (offset + 12 <= data.size()) {
        const uint32_t chunk_len = be32(data.data() + offset);
        if (chunk_len > data.size() - offset - 12) {
            error = "truncated PNG chunk";
            return false;
        }
        const uint8_t* type = data.data() + offset + 4;
        const uint8_t* chunk = data.data() + offset + 8;
        if (std::memcmp(type, "IHDR", 4) == 0) {
            if (chunk_len != 13) {
                error = "invalid PNG IHDR";
                return false;
            }
            w = be32(chunk);
            h = be32(chunk + 4);
            const int depth = chunk[8];
            color_type = chunk[9];
            const int compression = chunk[10];
            const int filter = chunk[11];
            const int interlace = chunk[12];
            if (depth != 8 || (color_type != 2 && color_type != 6) || compression != 0 ||
                filter != 0 || interlace != 0 || !w || !h) {
                error = "unsupported PNG format (need 8-bit RGB/RGBA, non-interlaced)";
                return false;
            }
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            if (idat.size() + chunk_len > 64u * 1024u * 1024u) {
                error = "LUT PNG too large";
                return false;
            }
            idat.insert(idat.end(), chunk, chunk + chunk_len);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        offset += 12u + chunk_len;
    }
    if (!w || !h) {
        error = "missing PNG IHDR";
        return false;
    }
    const uint32_t channels = color_type == 6 ? 4u : 3u;
    const uint64_t expected64 =
        uint64_t(h) * (1u + uint64_t(w) * channels);
    if (expected64 > 32u * 1024u * 1024u) {
        error = "LUT PNG too large";
        return false;
    }
    const size_t expected = static_cast<size_t>(expected64);
    std::vector<uint8_t> raw(expected);
    z_stream stream{};
    if (inflateInit(&stream) != Z_OK) {
        error = "zlib init failed";
        return false;
    }
    stream.next_in = idat.data();
    stream.avail_in = static_cast<uInt>(idat.size());
    stream.next_out = raw.data();
    stream.avail_out = static_cast<uInt>(raw.size());
    int result = Z_OK;
    while (result == Z_OK && stream.total_out < expected) {
        result = inflate(&stream, Z_FINISH);
        if (result == Z_BUF_ERROR && stream.avail_in == 0)
            break;
    }
    const bool inflate_ok = result == Z_STREAM_END && stream.total_out == expected;
    inflateEnd(&stream);
    if (!inflate_ok) {
        error = "cannot inflate PNG image data";
        return false;
    }

    const size_t row_bytes = size_t(w) * channels;
    std::vector<uint8_t> previous(row_bytes, 0);
    std::vector<uint8_t> row(row_bytes, 0);
    bgra.resize(size_t(w) * h * 4u);
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* source = raw.data() + size_t(y) * (row_bytes + 1u);
        const uint8_t filter = source[0];
        const uint8_t* scanline = source + 1;
        for (size_t x = 0; x < row_bytes; ++x) {
            const uint8_t left = x >= channels ? row[x - channels] : 0;
            const uint8_t up = previous[x];
            const uint8_t up_left = x >= channels ? previous[x - channels] : 0;
            uint8_t value = scanline[x];
            switch (filter) {
            case 0:
                break;
            case 1:
                value = uint8_t(value + left);
                break;
            case 2:
                value = uint8_t(value + up);
                break;
            case 3:
                value = uint8_t(value + ((int(left) + int(up)) / 2));
                break;
            case 4:
                value = uint8_t(value + paeth(left, up, up_left));
                break;
            default:
                error = "invalid PNG filter";
                return false;
            }
            row[x] = value;
        }
        for (uint32_t x = 0; x < w; ++x) {
            const uint8_t* pixel = row.data() + size_t(x) * channels;
            uint8_t* out = bgra.data() + (size_t(y) * w + x) * 4u;
            out[0] = pixel[2];
            out[1] = pixel[1];
            out[2] = pixel[0];
            out[3] = channels == 4 ? pixel[3] : 255u;
        }
        previous.swap(row);
    }
    width = w;
    height = h;
    return true;
}

} // namespace nfsu2
