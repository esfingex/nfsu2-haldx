// SPDX-License-Identifier: MIT
// Standalone tests for mod manifests and per-texture TPF exclusions.
#include "audio_bus.h"
#include "mods.h"
#include "png_lut.h"
#include "tpf.h"

#include <haldx/player/d3d9_bridge.h>
#include <zlib.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace {

constexpr uint8_t kPassword[42] = {
    0x73, 0x2A, 0x63, 0x7D, 0x5F, 0x0A, 0xA6, 0xBD, 0x7D, 0x65, 0x7E, 0x67, 0x61, 0x2A,
    0x7F, 0x7F, 0x74, 0x61, 0x67, 0x5B, 0x60, 0x70, 0x45, 0x74, 0x5C, 0x22, 0x74, 0x5D,
    0x6E, 0x6A, 0x73, 0x41, 0x77, 0x6E, 0x46, 0x47, 0x77, 0x49, 0x0C, 0x4B, 0x46, 0x6F,
};

void* g_overrideUser = nullptr;
HaldxD3D9TextureOverrideFn g_overrideCallback = nullptr;
HaldxD3D9PostFxSettings g_lastPostFx{};
std::vector<uint8_t> g_lastLut;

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

bool buildTpf(const std::string& path, uint32_t hash) {
    char name[64];
    std::snprintf(name, sizeof(name), "SPEED2.EXE_0x%08X.bmp", hash);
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
    append16(zip, uint16_t(std::strlen(name)));
    append16(zip, 0);
    zip.insert(zip.end(), name, name + std::strlen(name));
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
    append16(zip, uint16_t(std::strlen(name)));
    append16(zip, 0);
    append16(zip, 0);
    append16(zip, 0);
    append16(zip, 0);
    append32(zip, 0);
    append32(zip, local);
    zip.insert(zip.end(), name, name + std::strlen(name));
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

enum class ManifestMode { None, Exclude, Hide };

bool writeManifest(const std::filesystem::path& path, uint32_t hash, ManifestMode mode) {
    std::ofstream out(path, std::ios::trunc);
    if (!out)
        return false;
    out << "id = test-tpf\n"
        << "type = texture-tpf\n"
        << "file = test.tpf\n"
        << "enabled = 1\n"
        << "priority = 10\n";
    if (mode != ManifestMode::None) {
        char line[128];
        const char* key = mode == ManifestMode::Exclude ? "exclude_texture" : "hide_texture";
        std::snprintf(line, sizeof(line), "%s = 0x%08X, 0xDEADBEEF\n", key, hash);
        out << line;
    }
    return static_cast<bool>(out);
}

bool writeRubberbandManifest(const std::filesystem::path& path, const char* mode) {
    std::ofstream out(path, std::ios::trunc);
    if (!out)
        return false;
    out << "id = test-ai\n"
        << "type = native\n"
        << "feature = rubberband\n"
        << "enabled = 1\n";
    if (mode)
        out << "mode = " << mode << "\n";
    return static_cast<bool>(out);
}

bool writeUniqueVisualsManifest(const std::filesystem::path& path, bool enabled) {
    std::ofstream out(path, std::ios::trunc);
    if (!out)
        return false;
    out << "id = test-unique\n"
        << "type = native\n"
        << "feature = unique_visuals\n"
        << "enabled = " << (enabled ? "1" : "0") << "\n";
    return static_cast<bool>(out);
}

bool writeFeLightsManifest(const std::filesystem::path& path, bool enabled) {
    std::ofstream out(path, std::ios::trunc);
    if (!out)
        return false;
    out << "id = test-fe-lights\n"
        << "type = native\n"
        << "feature = fe_lights\n"
        << "enabled = " << (enabled ? "1" : "0") << "\n";
    return static_cast<bool>(out);
}

void appendChunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data) {
    auto be32 = [&](uint32_t v) {
        out.push_back(uint8_t(v >> 24));
        out.push_back(uint8_t(v >> 16));
        out.push_back(uint8_t(v >> 8));
        out.push_back(uint8_t(v));
    };
    be32(uint32_t(data.size()));
    const size_t type_at = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    const uint32_t crc = uint32_t(crc32(0, out.data() + type_at, uInt(4 + data.size())));
    be32(crc);
}

bool buildPngLut(const std::filesystem::path& path, uint32_t size) {
    const uint32_t width = size * size, height = size;
    std::vector<uint8_t> raw;
    raw.reserve(size_t(height) * (1 + size_t(width) * 3));
    for (uint32_t y = 0; y < height; ++y) {
        raw.push_back(0);
        for (uint32_t x = 0; x < width; ++x) {
            const uint32_t b = x / size, r = x % size, g = y;
            raw.push_back(uint8_t(r * 255u / (size - 1)));
            raw.push_back(uint8_t(g * 255u / (size - 1)));
            raw.push_back(uint8_t(b * 255u / (size - 1)));
        }
    }
    uLongf compressed_size = compressBound(uLong(raw.size()));
    std::vector<uint8_t> compressed(compressed_size);
    if (compress2(compressed.data(), &compressed_size, raw.data(), uLong(raw.size()),
                  Z_BEST_SPEED) != Z_OK)
        return false;
    compressed.resize(compressed_size);
    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    std::vector<uint8_t> ihdr;
    auto push_be = [&](uint32_t v) {
        ihdr.push_back(uint8_t(v >> 24));
        ihdr.push_back(uint8_t(v >> 16));
        ihdr.push_back(uint8_t(v >> 8));
        ihdr.push_back(uint8_t(v));
    };
    push_be(width);
    push_be(height);
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});
    appendChunk(png, "IHDR", ihdr);
    appendChunk(png, "IDAT", compressed);
    appendChunk(png, "IEND", {});
    FILE* file = std::fopen(path.string().c_str(), "wb");
    if (!file)
        return false;
    const bool ok = std::fwrite(png.data(), 1, png.size(), file) == png.size();
    std::fclose(file);
    return ok;
}

bool writePostfxManifest(const std::filesystem::path& path) {
    std::ofstream out(path, std::ios::trunc);
    if (!out)
        return false;
    out << "id = test-postfx\n"
        << "type = postfx\n"
        << "enabled = 1\n"
        << "priority = 30\n"
        << "preset = cinematic\n"
        << "lut = lut.png\n"
        << "lut_strength = 0.75\n";
    return static_cast<bool>(out);
}

bool writeDragSteeringManifest(const std::filesystem::path& path, bool enabled) {
    std::ofstream out(path, std::ios::trunc);
    if (!out)
        return false;
    out << "id = test-drag\n"
        << "type = native\n"
        << "feature = drag_steering\n"
        << "enabled = " << (enabled ? "1" : "0") << "\n";
    return static_cast<bool>(out);
}

bool writeOverlayManifest(const std::filesystem::path& path, const char* id, int priority,
                          bool enabled, const char* overlay) {
    std::ofstream out(path, std::ios::trunc);
    if (!out)
        return false;
    out << "id = " << id << "\n"
        << "type = overlay\n"
        << "enabled = " << (enabled ? "1" : "0") << "\n"
        << "priority = " << priority << "\n";
    if (overlay)
        out << "overlay = " << overlay << "\n";
    return static_cast<bool>(out);
}

bool writeTextFile(const std::filesystem::path& path, const char* text) {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error)
        return false;
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
    return static_cast<bool>(out);
}

int runOverride(const std::vector<uint8_t>& pixels,
                HaldxD3D9TextureReplacement* output = nullptr) {
    HaldxD3D9TextureUpload upload{};
    upload.width = 2;
    upload.height = 2;
    upload.levels = 1;
    upload.format = 21; // A8R8G8B8 (4 bytes/pixel)
    upload.pixels = pixels.data();
    upload.pitch = 8;
    upload.size = pixels.size();
    HaldxD3D9TextureReplacement replacement{};
    HaldxD3D9TextureReplacement* target = output ? output : &replacement;
    if (!g_overrideCallback)
        return -100;
    return g_overrideCallback(g_overrideUser, &upload, target);
}

} // namespace

void setD3D9TextureOverride(void* user, HaldxD3D9TextureOverrideFn callback) {
    g_overrideUser = user;
    g_overrideCallback = callback;
}

void setD3D9PostFx(const HaldxD3D9PostFxSettings* settings) {
    if (!settings) {
        g_lastPostFx = {};
        g_lastLut.clear();
        return;
    }
    g_lastPostFx = *settings;
    g_lastLut.clear();
    if (settings->lut_pixels && settings->lut_width && settings->lut_height) {
        const size_t bytes = size_t(settings->lut_width) * settings->lut_height * 4u;
        g_lastLut.assign(settings->lut_pixels, settings->lut_pixels + bytes);
    }
}

namespace nfsu2 {
bool audioBusAddVoice(const std::shared_ptr<PcmVoice>&) {
    return true;
}
void audioBusRemoveVoice(const std::shared_ptr<PcmVoice>&) {}
} // namespace nfsu2

int main() {
    std::vector<uint8_t> pixels(16);
    for (size_t i = 0; i < pixels.size(); ++i)
        pixels[i] = uint8_t(0x30 + i);
    const uint32_t hash = nfsu2::TpfArchive::texmodTextureHash(pixels.data(), pixels.size(), 2, 2,
                                                               21);
    if (!hash)
        return 1;

    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / ("nfsu2_mods_test_" + std::to_string(unique));
    const std::filesystem::path mod_dir = root / "test-tpf";
    const std::filesystem::path tpf_path = mod_dir / "test.tpf";
    const std::filesystem::path ini_path = mod_dir / "mod.ini";
    std::error_code ec;
    std::filesystem::create_directories(mod_dir, ec);
    if (ec || !buildTpf(tpf_path.string(), hash)) {
        std::filesystem::remove_all(root, ec);
        return 2;
    }

#ifdef _WIN32
    _putenv_s("NFSU2_MODS_DIR", root.string().c_str());
#else
    setenv("NFSU2_MODS_DIR", root.c_str(), 1);
#endif

    int status = 0;
    if (!writeManifest(ini_path, hash, ManifestMode::Exclude)) {
        status = 3;
    } else {
        nfsu2::modsInit("");
        if (!g_overrideCallback) {
            status = 4;
        } else if (runOverride(pixels) != 0) {
            status = 5; // excluded texture must leave the original game texture in place
        }
        nfsu2::modsShutdown();
    }
    if (status == 0) {
        if (!writeManifest(ini_path, hash, ManifestMode::None)) {
            status = 6;
        } else {
            nfsu2::modsInit("");
            HaldxD3D9TextureReplacement replacement{};
            if (!g_overrideCallback) {
                status = 7;
            } else if (runOverride(pixels, &replacement) != 1 || replacement.width != 2 ||
                       replacement.height != 2 || replacement.level_count != 1 ||
                       !replacement.levels) {
                status = 8; // without the exclusion the TPF entry still applies
            }
            nfsu2::modsShutdown();
        }
    }
    if (status == 0) {
        if (!writeManifest(ini_path, hash, ManifestMode::Hide)) {
            status = 9;
        } else {
            nfsu2::modsInit("");
            HaldxD3D9TextureReplacement replacement{};
            if (!g_overrideCallback) {
                status = 10;
            } else if (runOverride(pixels, &replacement) != 1 || replacement.width != 1 ||
                       replacement.height != 1 || replacement.format != 21 ||
                       replacement.level_count != 1 || !replacement.levels ||
                       !replacement.levels[0].pixels || replacement.levels[0].pixels[0] != 0 ||
                       replacement.levels[0].pixels[1] != 0 ||
                       replacement.levels[0].pixels[2] != 0 ||
                       replacement.levels[0].pixels[3] != 0) {
                status = 11; // hidden texture must resolve to a transparent replacement
            }
            nfsu2::modsShutdown();
        }
    }
    if (status == 0) {
        const std::filesystem::path ai_dir = root / "test-ai";
        const std::filesystem::path ai_ini = ai_dir / "mod.ini";
        std::filesystem::create_directories(ai_dir, ec);
        if (ec || !writeRubberbandManifest(ai_ini, "off")) {
            status = 12;
        } else {
            nfsu2::modsInit("");
            if (nfs_mods_rubberband_mode() != 2)
                status = 13;
            nfsu2::modsShutdown();
        }
        if (status == 0) {
            if (!writeRubberbandManifest(ai_ini, "noboost")) {
                status = 14;
            } else {
                nfsu2::modsInit("");
                if (nfs_mods_rubberband_mode() != 1)
                    status = 15;
                nfsu2::modsShutdown();
            }
        }
        if (status == 0) {
            if (!writeRubberbandManifest(ai_ini, "original")) {
                status = 16;
            } else {
                nfsu2::modsInit("");
                if (nfs_mods_rubberband_mode() != 0)
                    status = 17;
                nfsu2::modsShutdown();
            }
        }
        if (status == 0) {
            const std::filesystem::path unique_dir = root / "test-unique";
            const std::filesystem::path unique_ini = unique_dir / "mod.ini";
            std::filesystem::create_directories(unique_dir, ec);
            if (ec || !writeUniqueVisualsManifest(unique_ini, true)) {
                status = 18;
            } else {
                nfsu2::modsInit("");
                if (nfs_mods_unique_visuals_enabled() != 1)
                    status = 19;
                nfsu2::modsShutdown();
            }
            if (status == 0) {
                if (!writeUniqueVisualsManifest(unique_ini, false)) {
                    status = 20;
                } else {
                    nfsu2::modsInit("");
                    if (nfs_mods_unique_visuals_enabled() != 0)
                        status = 21;
                    nfsu2::modsShutdown();
                }
            }
        }
        if (status == 0) {
            const std::filesystem::path lights_dir = root / "test-fe-lights";
            const std::filesystem::path lights_ini = lights_dir / "mod.ini";
            std::filesystem::create_directories(lights_dir, ec);
            if (ec || !writeFeLightsManifest(lights_ini, true)) {
                status = 22;
            } else {
                nfsu2::modsInit("");
                if (nfs_mods_fe_lights_enabled() != 1)
                    status = 23;
                nfsu2::modsShutdown();
            }
            if (status == 0) {
                if (!writeFeLightsManifest(lights_ini, false)) {
                    status = 24;
                } else {
                    nfsu2::modsInit("");
                    if (nfs_mods_fe_lights_enabled() != 0)
                        status = 25;
                    nfsu2::modsShutdown();
                }
            }
        }
        if (status == 0) {
            const std::filesystem::path drag_dir = root / "test-drag";
            const std::filesystem::path drag_ini = drag_dir / "mod.ini";
            std::filesystem::create_directories(drag_dir, ec);
            if (ec || !writeDragSteeringManifest(drag_ini, true)) {
                status = 26;
            } else {
                nfsu2::modsInit("");
                if (nfs_mods_drag_steering_enabled() != 1)
                    status = 27;
                nfsu2::modsShutdown();
            }
            if (status == 0) {
                if (!writeDragSteeringManifest(drag_ini, false)) {
                    status = 28;
                } else {
                    nfsu2::modsInit("");
                    if (nfs_mods_drag_steering_enabled() != 0)
                        status = 29;
                    nfsu2::modsShutdown();
                }
            }
        }
        if (status == 0) {
            const std::filesystem::path lut_path = root / "lut.png";
            if (!buildPngLut(lut_path, 2)) {
                status = 30;
            } else {
                std::vector<uint8_t> bgra;
                uint32_t width = 0, height = 0;
                std::string error;
                const bool decoded =
                    nfsu2::loadPngLut(lut_path.string(), bgra, width, height, error);
                // size 2: 4x2; pixel (r=1,g=0,b=0) at x=1,y=0 is red -> BGRA 0,0,255,255
                if (!decoded || width != 4 || height != 2 || bgra.size() != 32 ||
                    bgra[4] != 0 || bgra[5] != 0 || bgra[6] != 255 || bgra[7] != 255) {
                    status = 31;
                }
            }
        }
        if (status == 0) {
            const std::filesystem::path postfx_dir = root / "test-postfx";
            const std::filesystem::path postfx_ini = postfx_dir / "mod.ini";
            std::filesystem::create_directories(postfx_dir, ec);
            if (ec || !buildPngLut(postfx_dir / "lut.png", 2) ||
                !writePostfxManifest(postfx_ini)) {
                status = 32;
            } else {
                nfsu2::modsInit("");
                const auto& fx = g_lastPostFx;
                const float eps = 0.0001f;
                if (std::abs(fx.contrast - 1.06f) > eps ||
                    std::abs(fx.saturation - 1.06f) > eps ||
                    std::abs(fx.sharpen - 0.25f) > eps ||
                    std::abs(fx.brightness - 0.03f) > eps || fx.lut_width != 4 ||
                    fx.lut_height != 2 || fx.lut_size != 2 ||
                    std::abs(fx.lut_strength - 0.75f) > eps || g_lastLut.size() != 32) {
                    status = 33;
                }
                nfsu2::modsShutdown();
            }
        }
        if (status == 0) {
            const std::filesystem::path low_dir = root / "overlay-low";
            const std::filesystem::path high_dir = root / "overlay-high";
            const bool setup_ok =
                writeTextFile(low_dir / "files" / "overlay" / "test.bin", "low") &&
                writeOverlayManifest(low_dir / "mod.ini", "overlay-low", 10, true, "files") &&
                writeTextFile(high_dir / "files" / "overlay" / "TEST.BIN", "high") &&
                writeOverlayManifest(high_dir / "mod.conf", "overlay-high", 20, true, nullptr);
            if (!setup_ok) {
                status = 35;
            } else {
                std::string host;
                nfsu2::modsInit("");
                if (!nfsu2::modsResolveFile("overlay/test.bin", host) ||
                    host.find("overlay-high") == std::string::npos) {
                    status = 36; // higher-priority overlay (mod.conf, default files dir) wins
                } else if (nfsu2::modsResolveFile("overlay/missing.bin", host)) {
                    status = 37;
                }
                nfsu2::modsShutdown();
            }
            if (status == 0) {
                std::string host;
                if (!writeOverlayManifest(high_dir / "mod.conf", "overlay-high", 20, false,
                                          nullptr)) {
                    status = 38;
                } else {
                    nfsu2::modsInit("");
                    if (!nfsu2::modsResolveFile("OVERLAY/TEST.BIN", host) ||
                        host.find("overlay-low") == std::string::npos) {
                        status = 39; // case-insensitive request falls back to the enabled overlay
                    }
                    nfsu2::modsShutdown();
                }
            }
        }
        if (status == 0) {
            const std::filesystem::path music_dir = root / "test-music";
            const std::filesystem::path music_ini = music_dir / "mod.ini";
            std::filesystem::create_directories(music_dir / "music", ec);
            std::ofstream manifest(music_ini, std::ios::trunc);
            manifest << "id = test-music\n"
                     << "type = music\n"
                     << "dir = music\n"
                     << "volume = 0.65\n"
                     << "loop = 1\n"
                     << "shuffle = 0\n"
                     << "enabled = 1\n";
            manifest.close();
            if (ec || !manifest) {
                status = 34;
            } else {
                nfsu2::modsInit("");
                nfsu2::modsTick();
                nfsu2::modsShutdown();
            }
        }
    }
#ifndef _WIN32
    unsetenv("NFSU2_MODS_DIR");
#endif
    std::filesystem::remove_all(root, ec);
    return status;
}
