// SPDX-License-Identifier: MIT
#include "mods.h"

#include "runtime_log.h"
#include "tpf.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef NFS_D3D9_BACKEND
#include <haldx/player/d3d9_bridge.h>
#endif

namespace nfsu2 {
namespace {

struct ModTexturePack {
    std::string id;
    std::string path;
    int priority = 0;
    TpfArchive archive;
};

struct ModState {
    std::vector<ModTexturePack> packs;
    std::unordered_map<uint32_t, std::vector<uint8_t>> decoded;
    std::unordered_map<uint32_t, std::pair<uint32_t, uint32_t>> dimensions;
    std::mutex mutex;
    bool initialized = false;
};

ModState g_state;

std::string trim(std::string value) {
    size_t start = 0;
    while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start])))
        ++start;
    size_t end = value.size();
    while (end > start && std::isspace(static_cast<unsigned char>(value[end - 1])))
        --end;
    return value.substr(start, end - start);
}

std::string lowerCopy(std::string value) {
    for (char& c : value)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return value;
}

std::unordered_map<std::string, std::string> readIni(const std::filesystem::path& path) {
    std::unordered_map<std::string, std::string> values;
    std::ifstream input(path);
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';')
            continue;
        const size_t equals = trimmed.find('=');
        if (equals == std::string::npos)
            continue;
        values[lowerCopy(trim(trimmed.substr(0, equals)))] = trim(trimmed.substr(equals + 1));
    }
    return values;
}

std::filesystem::path resolveModsDir(const std::string& game_root) {
    if (const char* env = std::getenv("NFSU2_MODS_DIR"); env && *env)
        return std::filesystem::path(env);
    std::error_code error;
    if (std::filesystem::is_directory("mods", error))
        return std::filesystem::path("mods");
    if (!game_root.empty()) {
        const auto in_game = std::filesystem::path(game_root) / "mods";
        if (std::filesystem::is_directory(in_game, error))
            return in_game;
    }
    return {};
}

bool safeRelativeFile(const std::string& value) {
    if (value.empty() || value[0] == '/' || value.find('\\') != std::string::npos ||
        value.find(':') != std::string::npos)
        return false;
    const std::filesystem::path path(value);
    for (const auto& part : path) {
        if (part == "..")
            return false;
    }
    return true;
}

#ifdef NFS_D3D9_BACKEND
int textureOverrideCallback(void* user, const HaldxD3D9TextureUpload* upload,
                            HaldxD3D9TextureReplacement* replacement) {
    if (!user || !upload || !replacement || !upload->pixels || !upload->width || !upload->height)
        return 0;
    auto* state = static_cast<ModState*>(user);
    const uint32_t hash = TpfArchive::texmodTextureHash(upload->pixels, upload->size, upload->width,
                                                        upload->height, upload->format);
    if (!hash)
        return 0;
    std::lock_guard<std::mutex> lock(state->mutex);
    auto cached = state->decoded.find(hash);
    if (cached != state->decoded.end()) {
        const auto dims = state->dimensions[hash];
        replacement->width = dims.first;
        replacement->height = dims.second;
        replacement->pixels = cached->second.data();
        replacement->pitch = replacement->width * 4u;
        return 1;
    }
    for (auto it = state->packs.rbegin(); it != state->packs.rend(); ++it) {
        if (!it->archive.hasHash(hash))
            continue;
        std::vector<uint8_t> bgra;
        uint32_t width = 0, height = 0;
        std::string error;
        if (!it->archive.decodeBgra(hash, bgra, width, height, error)) {
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Mods", "texture 0x%08x in %s failed: %s", hash,
                            it->id.c_str(), error.c_str());
            return 0;
        }
        if (state->decoded.size() >= 64) {
            state->decoded.clear();
            state->dimensions.clear();
        }
        state->dimensions[hash] = {width, height};
        auto inserted = state->decoded.emplace(hash, std::move(bgra));
        replacement->width = width;
        replacement->height = height;
        replacement->pixels = inserted.first->second.data();
        replacement->pitch = width * 4u;
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods", "texture 0x%08x replaced by %s (%ux%u %s)",
                        hash, it->id.c_str(), width, height, it->path.c_str());
        return 1;
    }
    return 0;
}
#endif

} // namespace

void modsInit(const std::string& game_root) {
    modsShutdown();
    const std::filesystem::path root = resolveModsDir(game_root);
    std::error_code error;
    if (!root.empty() && std::filesystem::is_directory(root, error)) {
        std::vector<ModTexturePack> packs;
        for (const auto& entry : std::filesystem::directory_iterator(root, error)) {
            if (!entry.is_directory(error))
                continue;
            const auto manifest_path = entry.path() / "mod.ini";
            const auto alt_path = entry.path() / "mod.conf";
            std::filesystem::path ini_path;
            if (std::filesystem::is_regular_file(manifest_path, error))
                ini_path = manifest_path;
            else if (std::filesystem::is_regular_file(alt_path, error))
                ini_path = alt_path;
            else
                continue;
            const auto values = readIni(ini_path);
            const auto id_it = values.find("id");
            std::string id =
                id_it != values.end() ? id_it->second : entry.path().filename().string();
            const auto enabled_it = values.find("enabled");
            const bool enabled =
                enabled_it == values.end() ||
                (enabled_it->second != "0" && lowerCopy(enabled_it->second) != "false");
            if (!enabled)
                continue;
            const auto type_it = values.find("type");
            const std::string type = type_it != values.end() ? lowerCopy(type_it->second) : "";
            if (type != "texture-tpf") {
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods", "mod %s: type '%s' not handled",
                                id.c_str(), type.c_str());
                continue;
            }
            const auto file_it = values.find("file");
            if (file_it == values.end() || !safeRelativeFile(file_it->second)) {
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Mods", "mod %s: invalid file", id.c_str());
                continue;
            }
            const auto archive_path = entry.path() / file_it->second;
            ModTexturePack pack;
            pack.id = id;
            pack.path = archive_path.string();
            if (const auto priority_it = values.find("priority"); priority_it != values.end())
                pack.priority = std::atoi(priority_it->second.c_str());
            std::string open_error;
            if (!pack.archive.open(archive_path.string(), open_error)) {
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Mods", "mod %s: %s", id.c_str(),
                                open_error.c_str());
                continue;
            }
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods", "loaded %s (%zu textures, priority %d)",
                            id.c_str(), pack.archive.entryCount(), pack.priority);
            packs.push_back(std::move(pack));
        }
        std::sort(packs.begin(), packs.end(), [](const ModTexturePack& a, const ModTexturePack& b) {
            if (a.priority != b.priority)
                return a.priority < b.priority;
            return a.id < b.id;
        });
        g_state.packs = std::move(packs);
    }
    if (g_state.packs.empty()) {
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods", "no active texture mods");
    } else {
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods", "%zu texture mod(s) active",
                        g_state.packs.size());
    }
    g_state.initialized = true;
#ifdef NFS_D3D9_BACKEND
    setD3D9TextureOverride(&g_state, textureOverrideCallback);
#endif
}

void modsShutdown() {
#ifdef NFS_D3D9_BACKEND
    setD3D9TextureOverride(nullptr, nullptr);
#endif
    std::lock_guard<std::mutex> lock(g_state.mutex);
    g_state.packs.clear();
    g_state.decoded.clear();
    g_state.dimensions.clear();
    g_state.initialized = false;
}

} // namespace nfsu2
