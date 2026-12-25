// SPDX-License-Identifier: MIT
// Standalone tests for the TexMod .tpf reader and texture decoder.
#include "tpf.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr uint8_t kPassword[42] = {
    0x73, 0x2A, 0x63, 0x7D, 0x5F, 0x0A, 0xA6, 0xBD, 0x7D, 0x65, 0x7E, 0x67, 0x61, 0x2A,
    0x7F, 0x7F, 0x74, 0x61, 0x67, 0x5B, 0x60, 0x70, 0x45, 0x74, 0x5C, 0x22, 0x74, 0x5D,
    0x6E, 0x6A, 0x73, 0x41, 0x77, 0x6E, 0x46, 0x47, 0x77, 0x49, 0x0C, 0x4B, 0x46, 0x6F,
};

uint32_t crcTable(uint32_t i) {
    uint32_t v = i;
    for (int b = 0; b < 8; ++b)
        v = (v & 1u) ? (0xEDB88320u ^ (v >> 1)) : (v >> 1);
    return v;
}
uint32_t zipCrc(const uint8_t* data, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i)
        c = crcTable((c ^ data[i]) & 0xFFu) ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

void append16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(uint8_t(x));
    v.push_back(uint8_t(x >> 8));
}
void append32(std::vector<uint8_t>& v, uint32_t x) {
    for (int i = 0; i < 4; ++i)
        v.push_back(uint8_t(x >> (8 * i)));
}

std::vector<uint8_t> encrypted(const std::vector<uint8_t>& plain, uint8_t check) {
    uint32_t k0 = 0x12345678u, k1 = 0x23456789u, k2 = 0x34567890u;
    auto update = [&](uint8_t b) {
        k0 = crcTable((k0 ^ b) & 0xFFu) ^ (k0 >> 8);
        k1 = (k1 + (k0 & 0xFFu)) * 134775813u + 1u;
        k2 = crcTable((k2 ^ (k1 >> 24)) & 0xFFu) ^ (k2 >> 8);
    };
    for (uint8_t b : kPassword)
        update(b);
    std::vector<uint8_t> body;
    auto push = [&](uint8_t p) {
        const uint16_t t = uint16_t((k2 | 2u) & 0xFFFFu);
        body.push_back(p ^ uint8_t((t * (t ^ 1u)) >> 8));
        update(p);
    };
    for (int i = 0; i < 11; ++i)
        push(0);
    push(check);
    for (uint8_t b : plain)
        push(b);
    return body;
}

std::vector<uint8_t> masked(std::vector<uint8_t> bytes) {
    const uint8_t mask[4] = {0xA4, 0x3F, 0xA4, 0x3F};
    for (size_t i = 0; i < bytes.size(); ++i)
        bytes[i] ^= mask[i & 3u];
    return bytes;
}

bool buildTpf(const std::string& path) {
    const std::string name = "SPEED2.EXE_0x12345678.bmp";
    // 2x2 24-bit BMP (stride 8).
    std::vector<uint8_t> bmp(54 + 16, 0);
    bmp[0] = 'B';
    bmp[1] = 'M';
    uint32_t file_size = uint32_t(bmp.size()), data_off = 54, dib = 40;
    std::memcpy(bmp.data() + 2, &file_size, 4);
    std::memcpy(bmp.data() + 10, &data_off, 4);
    std::memcpy(bmp.data() + 14, &dib, 4);
    int32_t w = 2, h = 2;
    uint16_t planes = 1, bpp = 24;
    std::memcpy(bmp.data() + 18, &w, 4);
    std::memcpy(bmp.data() + 22, &h, 4);
    std::memcpy(bmp.data() + 26, &planes, 2);
    std::memcpy(bmp.data() + 28, &bpp, 2);
    // Top row in bottom-up BMP is y=1: red(0,0,255), green(0,255,0); bottom row blue/white.
    const uint8_t rows[16] = {0, 0, 255, 0, 255, 0, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0};
    std::memcpy(bmp.data() + 54, rows, sizeof(rows));
    const uint32_t crc = zipCrc(bmp.data(), bmp.size());
    const std::vector<uint8_t> body = encrypted(bmp, uint8_t(crc >> 24));

    std::vector<uint8_t> zip;
    const uint32_t local = 0;
    append32(zip, 0x04034B50u);
    append16(zip, 20);
    append16(zip, 1);
    append16(zip, 0);
    append16(zip, 0);
    append16(zip, 0);
    append32(zip, crc);
    append32(zip, uint32_t(body.size()));
    append32(zip, uint32_t(bmp.size()));
    append16(zip, uint16_t(name.size()));
    append16(zip, 0);
    zip.insert(zip.end(), name.begin(), name.end());
    zip.insert(zip.end(), body.begin(), body.end());
    const uint32_t cd = uint32_t(zip.size());
    append32(zip, 0x02014B50u);
    append16(zip, 20);
    append16(zip, 20);
    append16(zip, 1);
    append16(zip, 0);
    append16(zip, 0);
    append16(zip, 0);
    append32(zip, crc);
    append32(zip, uint32_t(body.size()));
    append32(zip, uint32_t(bmp.size()));
    append16(zip, uint16_t(name.size()));
    append16(zip, 0);
    append16(zip, 0);
    append16(zip, 0);
    append16(zip, 0);
    append32(zip, 0);
    append32(zip, local);
    zip.insert(zip.end(), name.begin(), name.end());
    const uint32_t cd_size = uint32_t(zip.size()) - cd;
    append32(zip, 0x06054B50u);
    append16(zip, 0);
    append16(zip, 0);
    append16(zip, 1);
    append16(zip, 1);
    append32(zip, cd_size);
    append32(zip, cd);
    append16(zip, 0);
    const std::vector<uint8_t> out = masked(zip);
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f)
        return false;
    const bool ok = std::fwrite(out.data(), 1, out.size(), f) == out.size();
    std::fclose(f);
    return ok;
}

} // namespace

int main() {
    std::vector<uint8_t> vector(1024);
    for (size_t i = 0; i < vector.size(); ++i)
        vector[i] = uint8_t(i % 256);
    if (nfsu2::TpfArchive::texmodCrc(vector.data(), vector.size()) != 0x48F4B3D9u)
        return 1;

    const std::string path = "/tmp/nfsu2_haldx_test.tpf";
    if (!buildTpf(path))
        return 2;
    nfsu2::TpfArchive archive;
    std::string error;
    if (!archive.open(path, error) || archive.entryCount() != 1 || !archive.hasHash(0x12345678u)) {
        std::fprintf(stderr, "open failed: %s\n", error.c_str());
        std::remove(path.c_str());
        return 3;
    }
    std::vector<uint8_t> bgra;
    uint32_t width = 0, height = 0;
    if (!archive.decodeBgra(0x12345678u, bgra, width, height, error) || width != 2 || height != 2) {
        std::fprintf(stderr, "decode failed: %s\n", error.c_str());
        std::remove(path.c_str());
        return 4;
    }
    // Top-left pixel is blue (bottom-up BMP row order): B=255, G=0, R=0, A=255.
    if (bgra[0] != 255 || bgra[1] != 0 || bgra[2] != 0 || bgra[3] != 255) {
        std::remove(path.c_str());
        return 5;
    }
    std::remove(path.c_str());
    return 0;
}
