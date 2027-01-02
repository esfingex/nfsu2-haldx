// SPDX-License-Identifier: MIT
#include "mods.h"

#include "ea_trax_music.h"
#include "music_player.h"
#include "png_lut.h"
#include "runtime_log.h"
#include "tpf.h"

#include <algorithm>
#include <atomic>
#include <unistd.h>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#ifdef NFS_D3D9_BACKEND
#include <haldx/player/d3d9_bridge.h>
#endif

namespace nfsu2 {
namespace {

struct ModEntry {
    std::string id;
    int priority = 0;
    bool has_archive = false;
    bool has_postfx = false;
    bool has_no2_regen = false;
    float no2_regen_rate = 2.5f;
    bool has_rubberband = false;
    int rubberband_mode = 2;
    bool has_unique_visuals = false;
    bool has_fe_lights = false;
    bool has_drag_steering = false;
    bool has_music = false;
    std::string music_dir;
    float music_volume = 0.8f;
    bool music_loop = true;
    bool music_shuffle = false;
    bool music_map = true;
    bool music_fallback = true;
    bool music_random = false;
    bool music_native = true;
    float contrast = 1.0f;
    float saturation = 1.0f;
    float sharpen = 0.0f;
    float brightness = 0.0f;
    float lut_strength = 0.0f;
    uint32_t lut_width = 0;
    uint32_t lut_height = 0;
    uint32_t lut_size = 0;
    std::vector<uint8_t> lut_pixels;
    std::unordered_set<uint32_t> excluded_textures;
    std::unordered_set<uint32_t> hidden_textures;
    TpfArchive archive;
    std::vector<std::pair<std::string, std::string>> overlay_files;
};

#ifdef NFS_D3D9_BACKEND
struct CachedTexture {
    TpfTextureData data;
    std::vector<HaldxD3D9TextureLevel> levels;
    uint64_t bytes = 0;
    uint32_t hash = 0;
    std::list<uint32_t>::iterator lru;
};
#endif

struct ModState {
    std::vector<ModEntry> mods;
    std::unordered_map<std::string, std::string> overlay;
    bool no2_regen = false;
    float no2_regen_rate = 2.5f;
    int rubberband_mode = 0;
    bool unique_visuals = false;
    bool fe_lights = false;
    bool drag_steering = false;
#ifdef NFS_D3D9_BACKEND
    std::unordered_map<uint32_t, std::unique_ptr<CachedTexture>> cache;
    std::list<uint32_t> cache_lru;
    uint64_t cache_bytes = 0;
    uint64_t cache_budget_bytes = 512ULL * 1024ULL * 1024ULL;
    uint64_t perf_texture_callbacks = 0;
    uint64_t perf_texture_callback_ns = 0;
    uint64_t perf_texture_hash_ns = 0;
    uint64_t perf_texture_decodes = 0;
    uint64_t perf_texture_decode_ns = 0;
    uint64_t perf_cache_hits = 0;
    uint64_t perf_cache_misses = 0;
    uint64_t perf_cache_evictions = 0;
    std::vector<std::pair<size_t, uint32_t>> prefetch_jobs;
    std::vector<std::thread> prefetch_threads;
    std::atomic<size_t> prefetch_next{0};
    std::atomic<bool> prefetch_stop{false};
#endif
    std::atomic<bool> has_texture_mods{false};
    std::mutex mutex;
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

bool parseBool(const std::string& value, bool fallback) {
    const std::string text = lowerCopy(trim(value));
    if (text == "1" || text == "true" || text == "yes" || text == "on")
        return true;
    if (text == "0" || text == "false" || text == "no" || text == "off")
        return false;
    return fallback;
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
        const std::string key = lowerCopy(trim(trimmed.substr(0, equals)));
        const std::string value = trim(trimmed.substr(equals + 1));
        auto existing = values.find(key);
        if (existing == values.end())
            values.emplace(key, value);
        else if (key == "exclude_texture" || key == "hide_texture")
            existing->second += "," + value;
        else
            existing->second = value;
    }
    return values;
}

std::unordered_set<uint32_t> parseTextureHashList(const std::string& value) {
    std::unordered_set<uint32_t> hashes;
    std::string token;
    auto flush = [&]() {
        if (token.empty())
            return;
        errno = 0;
        char* end = nullptr;
        const unsigned long parsed = std::strtoul(token.c_str(), &end, 0);
        if (errno == 0 && end && *end == '\0' && parsed <= 0xfffffffful) {
            hashes.insert(static_cast<uint32_t>(parsed));
        } else {
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Mods", "invalid exclude_texture '%s'",
                            token.c_str());
        }
        token.clear();
    };
    for (const char c : value) {
        if (std::isspace(static_cast<unsigned char>(c)) || c == ',' || c == ';')
            flush();
        else
            token.push_back(c);
    }
    flush();
    return hashes;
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

bool safeRelativePath(const std::string& value) {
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

std::vector<std::pair<std::string, std::string>>
scanOverlay(const std::filesystem::path& directory) {
    std::vector<std::pair<std::string, std::string>> files;
    std::error_code error;
    if (!std::filesystem::is_directory(directory, error))
        return files;
    for (std::filesystem::recursive_directory_iterator it(directory, error), end;
         !error && it != end; it.increment(error)) {
        if (!it->is_regular_file(error))
            continue;
        const auto relative = it->path().lexically_relative(directory);
        if (relative.empty())
            continue;
        std::string key = relative.generic_string();
        if (!safeRelativePath(key))
            continue;
        files.emplace_back(lowerCopy(key), it->path().string());
    }
    return files;
}

#ifdef NFS_D3D9_BACKEND
uint64_t availableMemoryMiB() {
#if defined(__linux__)
    std::ifstream meminfo("/proc/meminfo");
    std::string key;
    unsigned long long kb = 0;
    while (meminfo >> key >> kb) {
        if (key == "MemAvailable:") {
            meminfo.close();
            return kb / 1024ULL;
        }
        std::string rest;
        std::getline(meminfo, rest);
    }
#endif
    unsigned long long ram_mb = 0;
#if defined(_SC_PHYS_PAGES) && defined(_SC_PAGESIZE)
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long page_size = sysconf(_SC_PAGESIZE);
    if (pages > 0 && page_size > 0)
        ram_mb = static_cast<unsigned long long>(pages) *
                 static_cast<unsigned long long>(page_size) / (1024ULL * 1024ULL);
#endif
    return ram_mb / 2ULL; // conservative fallback when MemAvailable is unavailable
}

uint64_t textureCacheBudgetBytes() {
    if (const char* env = std::getenv("NFSU2_TEXTURE_CACHE_MB"); env && *env) {
        char* end = nullptr;
        errno = 0;
        const unsigned long long mb = std::strtoull(env, &end, 10);
        if (errno == 0 && end != env && *end == '\0' && mb >= 1 && mb <= 16384)
            return static_cast<uint64_t>(mb) * 1024ULL * 1024ULL;
    }
    const unsigned long long available_mb = availableMemoryMiB();
    // Keep a generous cache (a quarter of currently available memory, clamped)
    // so the decoded TPF working set stays resident without evictions.
    unsigned long long budget_mb = available_mb / 4ULL;
    if (budget_mb < 256)
        budget_mb = 256;
    if (budget_mb > 8192)
        budget_mb = 8192;
    if (available_mb > 0 && budget_mb > available_mb)
        budget_mb = available_mb;
    return budget_mb * 1024ULL * 1024ULL;
}

uint64_t cachedTextureBytes(const CachedTexture& entry) {
    return entry.data.storage.size() +
           entry.levels.size() * sizeof(HaldxD3D9TextureLevel) + sizeof(CachedTexture);
}

void clearTextureCache(ModState& state) {
    state.cache.clear();
    state.cache_lru.clear();
    state.cache_bytes = 0;
}

void evictOldestTexture(ModState& state) {
    if (state.cache_lru.empty())
        return;
    const uint32_t hash = state.cache_lru.back();
    state.cache_lru.pop_back();
    const auto found = state.cache.find(hash);
    if (found == state.cache.end())
        return;
    state.cache_bytes -= found->second->bytes;
    state.cache.erase(found);
    ++state.perf_cache_evictions;
}

std::unique_ptr<CachedTexture> makeCachedTexture(TpfTextureData data, uint32_t hash) {
    auto entry = std::make_unique<CachedTexture>();
    entry->data = std::move(data);
    entry->levels.reserve(entry->data.levels.size());
    for (const auto& level : entry->data.levels) {
        entry->levels.push_back({entry->data.storage.data() + level.offset, level.pitch,
                                 level.size});
    }
    entry->hash = hash;
    entry->bytes = cachedTextureBytes(*entry);
    return entry;
}

CachedTexture* insertCachedTexture(ModState& state, uint32_t hash,
                                   std::unique_ptr<CachedTexture> entry) {
    const uint64_t new_bytes = entry->bytes;
    while (state.cache_budget_bytes > 0 && !state.cache_lru.empty() &&
           state.cache_bytes + new_bytes > state.cache_budget_bytes)
        evictOldestTexture(state);
    state.cache_lru.push_front(hash);
    entry->lru = state.cache_lru.begin();
    state.cache_bytes += new_bytes;
    auto inserted = state.cache.emplace(hash, std::move(entry));
    return inserted.first->second.get();
}

void touchCachedTexture(ModState& state, CachedTexture& entry) {
    state.cache_lru.splice(state.cache_lru.begin(), state.cache_lru, entry.lru);
    entry.lru = state.cache_lru.begin();
}

void prefetchWorker(ModState* state) {
    for (;;) {
        if (state->prefetch_stop.load(std::memory_order_relaxed))
            break;
        const size_t index = state->prefetch_next.fetch_add(1, std::memory_order_relaxed);
        if (index >= state->prefetch_jobs.size())
            break;
        const auto job = state->prefetch_jobs[index];
        if (job.first >= state->mods.size())
            continue;
        const ModEntry& mod = state->mods[job.first];
        if (!mod.has_archive || mod.excluded_textures.count(job.second) != 0 ||
            mod.hidden_textures.count(job.second) != 0)
            continue;
        TpfTextureData data;
        std::string error;
        if (!mod.archive.decodeTexture(job.second, data, error))
            continue;
        if (state->prefetch_stop.load(std::memory_order_relaxed))
            break;
        std::lock_guard<std::mutex> lock(state->mutex);
        if (state->prefetch_stop.load(std::memory_order_relaxed))
            break;
        if (state->cache.find(job.second) != state->cache.end())
            continue;
        insertCachedTexture(*state, job.second, makeCachedTexture(std::move(data), job.second));
    }
}

void startTexturePrefetch(ModState& state) {
    if (const char* env = std::getenv("NFSU2_TPF_PREFETCH"); env && *env) {
        const std::string value = lowerCopy(trim(env));
        if (value == "0" || value == "false" || value == "off" || value == "no")
            return;
    }
    if (state.cache_budget_bytes < 128ULL * 1024ULL * 1024ULL)
        return;
    state.prefetch_jobs.clear();
    for (size_t i = 0; i < state.mods.size(); ++i) {
        const ModEntry& mod = state.mods[i];
        if (!mod.has_archive)
            continue;
        for (const uint32_t hash : mod.archive.textureHashes()) {
            if (mod.excluded_textures.count(hash) != 0 || mod.hidden_textures.count(hash) != 0)
                continue;
            state.prefetch_jobs.emplace_back(i, hash);
        }
    }
    if (state.prefetch_jobs.empty())
        return;
    unsigned threads = std::thread::hardware_concurrency();
    if (threads == 0)
        threads = 1;
    if (const char* env = std::getenv("NFSU2_TPF_PREFETCH_THREADS"); env && *env) {
        const int parsed = std::atoi(env);
        if (parsed >= 1 && parsed <= 8)
            threads = static_cast<unsigned>(parsed);
    } else {
        threads = std::max(1u, std::min(8u, threads / 4u > 0 ? threads / 4u : 1u));
    }
    state.prefetch_next.store(0);
    state.prefetch_stop.store(false);
    const size_t jobs = state.prefetch_jobs.size();
    for (unsigned i = 0; i < threads; ++i)
        state.prefetch_threads.emplace_back(prefetchWorker, &state);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods",
                    "texture prefetch: %zu TPF entries with %u worker(s)", jobs, threads);
}

void stopTexturePrefetch(ModState& state) {
    state.prefetch_stop.store(true);
    std::vector<std::thread> threads;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        threads.swap(state.prefetch_threads);
    }
    for (auto& thread : threads) {
        if (thread.joinable())
            thread.join();
    }
    std::lock_guard<std::mutex> lock(state.mutex);
    state.prefetch_jobs.clear();
    state.prefetch_next.store(0);
}

struct TextureCallbackTimer {
    ModState* state;
    std::chrono::steady_clock::time_point start;
    ~TextureCallbackTimer() {
        const uint64_t elapsed = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() -
                                                                 start)
                .count());
        std::lock_guard<std::mutex> lock(state->mutex);
        ++state->perf_texture_callbacks;
        state->perf_texture_callback_ns += elapsed;
    }
};

int textureOverrideCallback(void* user, const HaldxD3D9TextureUpload* upload,
                            HaldxD3D9TextureReplacement* replacement) {
    if (!user || !upload || !replacement || !upload->pixels || !upload->width || !upload->height)
        return 0;
    auto* state = static_cast<ModState*>(user);
    if (!state->has_texture_mods.load(std::memory_order_relaxed))
        return 0;
    TextureCallbackTimer timer{state, std::chrono::steady_clock::now()};
    const auto hash_start = std::chrono::steady_clock::now();
    const uint32_t hash = TpfArchive::texmodTextureHash(upload->pixels, upload->size, upload->width,
                                                        upload->height, upload->format);
    const uint64_t hash_ns = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - hash_start)
            .count());
    if (!hash)
        return 0;
    std::lock_guard<std::mutex> lock(state->mutex);
    state->perf_texture_hash_ns += hash_ns;
    auto cached = state->cache.find(hash);
    if (cached != state->cache.end()) {
        ++state->perf_cache_hits;
        touchCachedTexture(*state, *cached->second);
    } else {
        ++state->perf_cache_misses;
        CachedTexture* resolved = nullptr;
        const ModEntry* hidden_by = nullptr;
        for (auto it = state->mods.rbegin(); it != state->mods.rend(); ++it) {
            if (it->hidden_textures.count(hash) != 0) {
                hidden_by = &*it;
                break;
            }
            if (!it->has_archive || it->excluded_textures.count(hash) != 0 ||
                !it->archive.hasHash(hash))
                continue;
            TpfTextureData data;
            std::string error;
            const auto decode_start = std::chrono::steady_clock::now();
            const bool decoded = it->archive.decodeTexture(hash, data, error);
            const uint64_t decode_ns = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now() - decode_start)
                    .count());
            state->perf_texture_decode_ns += decode_ns;
            if (!decoded) {
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Mods", "texture 0x%08x in %s failed: %s",
                                hash, it->id.c_str(), error.c_str());
                return 0;
            }
            ++state->perf_texture_decodes;
            resolved = insertCachedTexture(*state, hash, makeCachedTexture(std::move(data), hash));
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods",
                            "texture 0x%08x replaced by %s (%ux%u format=%08x levels=%zu)", hash,
                            it->id.c_str(), resolved->data.width, resolved->data.height,
                            resolved->data.format, resolved->levels.size());
            break;
        }
        if (!resolved && hidden_by) {
            TpfTextureData data;
            data.width = 1;
            data.height = 1;
            data.format = 21;
            data.storage.assign(4, 0); // BGRA8 transparent pixel
            data.levels.push_back({0, 4, 4});
            resolved = insertCachedTexture(*state, hash, makeCachedTexture(std::move(data), hash));
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods", "texture 0x%08x hidden by %s", hash,
                            hidden_by->id.c_str());
        }
        if (!resolved)
            return 0;
        cached = state->cache.find(hash);
        if (cached == state->cache.end())
            return 0;
    }
    const CachedTexture& entry = *cached->second;
    replacement->width = entry.data.width;
    replacement->height = entry.data.height;
    replacement->format = entry.data.format;
    replacement->level_count = static_cast<uint32_t>(entry.levels.size());
    replacement->levels = entry.levels.data();
    return 1;
}
#endif

} // namespace

void modsInit(const std::string& game_root) {
    modsShutdown();
    std::vector<ModEntry> mods;
    const std::filesystem::path root = resolveModsDir(game_root);
    std::error_code error;
    if (!root.empty() && std::filesystem::is_directory(root, error)) {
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
            ModEntry mod;
            mod.id = id;
            if (const auto priority_it = values.find("priority"); priority_it != values.end())
                mod.priority = std::atoi(priority_it->second.c_str());
            std::string overlay_name = "files";
            if (const auto overlay_it = values.find("overlay"); overlay_it != values.end())
                overlay_name = overlay_it->second;
            if (safeRelativePath(overlay_name))
                mod.overlay_files = scanOverlay(entry.path() / overlay_name);
            else
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Mods", "mod %s: invalid overlay path",
                                id.c_str());
            if (const auto excluded_it = values.find("exclude_texture");
                excluded_it != values.end())
                mod.excluded_textures = parseTextureHashList(excluded_it->second);
            if (const auto hidden_it = values.find("hide_texture"); hidden_it != values.end())
                mod.hidden_textures = parseTextureHashList(hidden_it->second);
            const auto type_it = values.find("type");
            const std::string type = type_it != values.end() ? lowerCopy(type_it->second) : "";
            if (type == "texture-tpf") {
                const auto file_it = values.find("file");
                if (file_it == values.end() || !safeRelativePath(file_it->second)) {
                    NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Mods", "mod %s: invalid file",
                                    id.c_str());
                } else {
                    const auto archive_path = entry.path() / file_it->second;
                    std::string open_error;
                    if (mod.archive.open(archive_path.string(), open_error)) {
                        mod.has_archive = true;
                    } else {
                        NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Mods", "mod %s: %s", id.c_str(),
                                        open_error.c_str());
                    }
                }
            } else if (type == "postfx") {
                mod.has_postfx = true;
                float contrast = 1.05f, saturation = 1.08f, sharpen = 0.30f, brightness = 0.0f;
                std::string preset = "default";
                if (const auto preset_it = values.find("preset"); preset_it != values.end())
                    preset = lowerCopy(preset_it->second);
                if (preset == "subtle") {
                    contrast = 1.03f;
                    saturation = 1.04f;
                    sharpen = 0.15f;
                } else if (preset == "vivid") {
                    contrast = 1.08f;
                    saturation = 1.18f;
                    sharpen = 0.35f;
                } else if (preset == "cinematic") {
                    contrast = 1.06f;
                    saturation = 1.06f;
                    sharpen = 0.25f;
                    brightness = 0.03f;
                } else if (preset == "sharp") {
                    contrast = 1.03f;
                    saturation = 1.05f;
                    sharpen = 0.55f;
                } else if (preset == "none" || preset == "neutral") {
                    contrast = 1.0f;
                    saturation = 1.0f;
                    sharpen = 0.0f;
                    brightness = 0.0f;
                } else if (preset != "default") {
                    NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Mods",
                                    "mod %s: unknown postfx preset '%s'", id.c_str(),
                                    preset.c_str());
                }
                auto value = [&](const char* key, float fallback) {
                    const auto it = values.find(key);
                    return it != values.end() ? static_cast<float>(std::atof(it->second.c_str()))
                                              : fallback;
                };
                mod.contrast = value("contrast", contrast);
                mod.saturation = value("saturation", saturation);
                mod.sharpen = value("sharpen", sharpen);
                mod.brightness = value("brightness", brightness);
                mod.lut_strength = value("lut_strength", 1.0f);
                if (const auto lut_it = values.find("lut"); lut_it != values.end()) {
                    if (!safeRelativePath(lut_it->second)) {
                        NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Mods",
                                        "mod %s: invalid LUT path", id.c_str());
                    } else {
                        std::vector<uint8_t> pixels;
                        uint32_t width = 0, height = 0;
                        std::string lut_error;
                        const auto lut_path = entry.path() / lut_it->second;
                        if (!loadPngLut(lut_path.string(), pixels, width, height, lut_error)) {
                            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Mods",
                                            "mod %s: LUT '%s' failed: %s", id.c_str(),
                                            lut_it->second.c_str(), lut_error.c_str());
                        } else if (height < 2 || height > 64 || width != height * height) {
                            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Mods",
                                            "mod %s: LUT must be N*N wide by N high (got %ux%u)",
                                            id.c_str(), width, height);
                        } else {
                            mod.lut_pixels = std::move(pixels);
                            mod.lut_width = width;
                            mod.lut_height = height;
                            mod.lut_size = height;
                        }
                    }
                }
            } else if (type == "music") {
                std::string dir = "music";
                bool valid = true;
                if (const auto dir_it = values.find("dir"); dir_it != values.end()) {
                    if (!safeRelativePath(dir_it->second)) {
                        NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Mods",
                                        "mod %s: invalid music dir", id.c_str());
                        valid = false;
                    } else {
                        dir = dir_it->second;
                    }
                }
                if (valid) {
                    mod.has_music = true;
                    mod.music_dir = std::filesystem::absolute(entry.path() / dir).string();
                    if (const auto volume_it = values.find("volume"); volume_it != values.end()) {
                        const float parsed =
                            static_cast<float>(std::atof(volume_it->second.c_str()));
                        mod.music_volume = std::clamp(parsed, 0.0f, 1.0f);
                    }
                    if (const auto loop_it = values.find("loop"); loop_it != values.end())
                        mod.music_loop = parseBool(loop_it->second, true);
                    if (const auto shuffle_it = values.find("shuffle");
                        shuffle_it != values.end())
                        mod.music_shuffle = parseBool(shuffle_it->second, false);
                    if (const auto map_it = values.find("map"); map_it != values.end())
                        mod.music_map = parseBool(map_it->second, true);
                    if (const auto fallback_it = values.find("fallback_original");
                        fallback_it != values.end())
                        mod.music_fallback = parseBool(fallback_it->second, true);
                    if (const auto random_it = values.find("random");
                        random_it != values.end())
                        mod.music_random = parseBool(random_it->second, false);
                    if (const auto native_it = values.find("native");
                        native_it != values.end())
                        mod.music_native = parseBool(native_it->second, true);
                }
            } else if (type == "native") {
                const auto feature_it = values.find("feature");
                const std::string feature =
                    feature_it != values.end() ? lowerCopy(feature_it->second) : "";
                if (feature == "no2_regen") {
                    mod.has_no2_regen = true;
                    if (const auto rate_it = values.find("rate"); rate_it != values.end())
                        mod.no2_regen_rate = static_cast<float>(std::atof(rate_it->second.c_str()));
                } else if (feature == "rubberband") {
                    mod.has_rubberband = true;
                    mod.rubberband_mode = 2;
                    if (const auto mode_it = values.find("mode"); mode_it != values.end()) {
                        const std::string mode = lowerCopy(mode_it->second);
                        if (mode == "noboost") {
                            mod.rubberband_mode = 1;
                        } else if (mode == "off" || mode.empty()) {
                            mod.rubberband_mode = 2;
                        } else if (mode == "original" || mode == "on" || mode == "default") {
                            mod.rubberband_mode = 0;
                        } else {
                            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Mods",
                                            "mod %s: invalid rubberband mode '%s'", id.c_str(),
                                            mode_it->second.c_str());
                        }
                    }
                } else if (feature == "unique_visuals") {
                    mod.has_unique_visuals = true;
                } else if (feature == "fe_lights") {
                    mod.has_fe_lights = true;
                } else if (feature == "drag_steering") {
                    mod.has_drag_steering = true;
                } else {
                    NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods",
                                    "mod %s: native feature '%s' not handled", id.c_str(),
                                    feature.c_str());
                    continue;
                }
            } else if (!type.empty() && type != "overlay" && type != "file-overlay") {
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods", "mod %s: type '%s' not handled",
                                id.c_str(), type.c_str());
                continue;
            }
            if (!mod.has_archive && !mod.has_postfx && !mod.has_no2_regen && !mod.has_rubberband &&
                !mod.has_unique_visuals && !mod.has_fe_lights && !mod.has_drag_steering &&
                !mod.has_music && mod.overlay_files.empty() && mod.hidden_textures.empty()) {
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Mods", "mod %s: no active files",
                                id.c_str());
                continue;
            }
            for (const uint32_t excluded : mod.excluded_textures) {
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods", "mod %s excludes texture 0x%08x",
                                id.c_str(), excluded);
            }
            for (const uint32_t hidden : mod.hidden_textures) {
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods", "mod %s hides texture 0x%08x",
                                id.c_str(), hidden);
            }
            NFS_RUNTIME_LOG(
                ANDROID_LOG_INFO, "NFSU2-Mods",
                "loaded %s (textures=%zu excluded=%zu hidden=%zu overlay=%zu postfx=%d music=%d "
                "native=%d priority=%d)",
                id.c_str(), mod.has_archive ? mod.archive.entryCount() : size_t(0),
                mod.excluded_textures.size(), mod.hidden_textures.size(), mod.overlay_files.size(),
                int(mod.has_postfx), int(mod.has_music), int(mod.has_no2_regen), mod.priority);
            mods.push_back(std::move(mod));
        }
    }
    std::sort(mods.begin(), mods.end(), [](const ModEntry& a, const ModEntry& b) {
        if (a.priority != b.priority)
            return a.priority < b.priority;
        return a.id < b.id;
    });
    std::unordered_map<std::string, std::string> overlay;
    for (const auto& mod : mods) {
        for (const auto& item : mod.overlay_files)
            overlay[item.first] = item.second;
    }
    {
        std::lock_guard<std::mutex> lock(g_state.mutex);
        g_state.no2_regen = false;
        g_state.no2_regen_rate = 2.5f;
        g_state.rubberband_mode = 0;
        g_state.unique_visuals = false;
        g_state.fe_lights = false;
        g_state.drag_steering = false;
        for (const auto& mod : mods) {
            if (mod.has_no2_regen) {
                g_state.no2_regen = true;
                g_state.no2_regen_rate = mod.no2_regen_rate;
            }
            if (mod.has_rubberband)
                g_state.rubberband_mode = mod.rubberband_mode;
            if (mod.has_unique_visuals)
                g_state.unique_visuals = true;
            if (mod.has_fe_lights)
                g_state.fe_lights = true;
            if (mod.has_drag_steering)
                g_state.drag_steering = true;
        }
        if (g_state.rubberband_mode != 0) {
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods", "rubberband mode=%s",
                            g_state.rubberband_mode == 1 ? "noboost" : "off");
        }
        if (g_state.unique_visuals)
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods",
                            "unique visual parts after Caleb enabled");
        if (g_state.fe_lights)
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods",
                            "front-end car lights enabled");
        if (g_state.drag_steering)
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods",
                            "normal steering in drag races enabled");
        g_state.mods = std::move(mods);
        g_state.overlay = std::move(overlay);
#ifdef NFS_D3D9_BACKEND
        clearTextureCache(g_state);
        g_state.perf_texture_callbacks = 0;
        g_state.perf_texture_callback_ns = 0;
        g_state.perf_texture_hash_ns = 0;
        g_state.perf_texture_decodes = 0;
        g_state.perf_texture_decode_ns = 0;
        g_state.perf_cache_hits = 0;
        g_state.perf_cache_misses = 0;
        g_state.perf_cache_evictions = 0;
        g_state.cache_budget_bytes = textureCacheBudgetBytes();
        bool has_texture_mods = false;
        for (const auto& mod : g_state.mods) {
            if (mod.has_archive || !mod.hidden_textures.empty()) {
                has_texture_mods = true;
                break;
            }
        }
        g_state.has_texture_mods.store(has_texture_mods, std::memory_order_relaxed);
#endif
    }
#ifdef NFS_D3D9_BACKEND
    const ModEntry* postfx = nullptr;
    for (const auto& mod : g_state.mods)
        if (mod.has_postfx)
            postfx = &mod;
    if (postfx) {
        HaldxD3D9PostFxSettings settings{};
        settings.struct_size = sizeof(settings);
        settings.contrast = postfx->contrast;
        settings.saturation = postfx->saturation;
        settings.sharpen = postfx->sharpen;
        settings.brightness = postfx->brightness;
        settings.lut_width = postfx->lut_width;
        settings.lut_height = postfx->lut_height;
        settings.lut_size = postfx->lut_size;
        settings.lut_strength = postfx->lut_strength;
        settings.lut_pixels =
            postfx->lut_pixels.empty() ? nullptr : postfx->lut_pixels.data();
        setD3D9PostFx(&settings);
        NFS_RUNTIME_LOG(
            ANDROID_LOG_INFO, "NFSU2-Mods",
            "postfx active: %s contrast=%.2f saturation=%.2f sharpen=%.2f brightness=%.2f lut=%s",
            postfx->id.c_str(), settings.contrast, settings.saturation, settings.sharpen,
            settings.brightness,
            postfx->lut_pixels.empty()
                ? "none"
                : (std::to_string(postfx->lut_size) + " strength=" +
                   std::to_string(postfx->lut_strength))
                      .c_str());
    } else {
        setD3D9PostFx(nullptr);
    }
#endif
#ifdef NFS_D3D9_BACKEND
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods",
                    "texture cache budget=%llu MiB (available=%llu MiB, auto unless NFSU2_TEXTURE_CACHE_MB)",
                    static_cast<unsigned long long>(g_state.cache_budget_bytes / (1024ULL * 1024ULL)),
                    static_cast<unsigned long long>(availableMemoryMiB()));
#endif
    if (g_state.mods.empty())
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods", "no active mods");
    else
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Mods", "%zu mod(s) active, %zu overlay file(s)",
                        g_state.mods.size(), g_state.overlay.size());
#ifdef NFS_D3D9_BACKEND
    setD3D9TextureOverride(&g_state, textureOverrideCallback);
    startTexturePrefetch(g_state);
#endif
    const ModEntry* music = nullptr;
    for (const auto& mod : g_state.mods)
        if (mod.has_music)
            music = &mod;
    if (music) {
        MusicConfig config;
        config.directory = music->music_dir;
        config.game_root = game_root;
        config.volume = music->music_volume;
        config.loop = music->music_loop;
        config.shuffle = music->music_shuffle;
        config.map_soundtrack = music->music_map;
        config.fallback_original = music->music_fallback;
        config.random = music->music_random;
        const bool nativeMode =
            music->music_native && music->music_map && !music->music_random;
        bool nativeStarted = false;
        if (nativeMode) {
            nativeStarted =
                nfs_ea_trax_start(config.directory.c_str(), config.fallback_original ? 1 : 0) != 0;
            if (!nativeStarted)
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Music",
                                "native EA Trax found no mapped FLAC tracks; using independent player");
        }
        if (nativeStarted) {
            nfs_ea_trax_set_original_muted(0);
        } else {
            musicModStart(config);
            const bool active = musicModActive();
            nfs_ea_trax_set_original_muted(active ? 1 : 0);
            if (active)
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music",
                                "independent music player active; game music stream muted");
        }
    } else {
        nfs_ea_trax_set_original_muted(0);
        nfs_ea_trax_shutdown();
    }
}

void modsTick(uint32_t flow) {
    musicModTick(flow);
}

void modsShutdown() {
#ifdef NFS_D3D9_BACKEND
    stopTexturePrefetch(g_state);
    setD3D9TextureOverride(nullptr, nullptr);
    setD3D9PostFx(nullptr);
#endif
    nfs_ea_trax_set_original_muted(0);
    nfs_ea_trax_shutdown();
    musicModShutdown();
    std::lock_guard<std::mutex> lock(g_state.mutex);
    g_state.mods.clear();
    g_state.overlay.clear();
    g_state.no2_regen = false;
    g_state.rubberband_mode = 0;
    g_state.unique_visuals = false;
    g_state.fe_lights = false;
    g_state.drag_steering = false;
#ifdef NFS_D3D9_BACKEND
    clearTextureCache(g_state);
    g_state.has_texture_mods.store(false, std::memory_order_relaxed);
#endif
}

ModPerfStats modsPerfStats() {
    ModPerfStats stats;
#ifdef NFS_D3D9_BACKEND
    std::lock_guard<std::mutex> lock(g_state.mutex);
    stats.texture_callbacks = g_state.perf_texture_callbacks;
    stats.texture_callback_ns = g_state.perf_texture_callback_ns;
    stats.texture_hash_ns = g_state.perf_texture_hash_ns;
    stats.texture_decodes = g_state.perf_texture_decodes;
    stats.texture_decode_ns = g_state.perf_texture_decode_ns;
    stats.cache_hits = g_state.perf_cache_hits;
    stats.cache_misses = g_state.perf_cache_misses;
    stats.cache_evictions = g_state.perf_cache_evictions;
    stats.cache_entries = g_state.cache.size();
    stats.cache_bytes = g_state.cache_bytes;
#endif
    return stats;
}

bool modsResolveFile(const std::string& relative_lower, std::string& host_path) {
    const auto found = g_state.overlay.find(lowerCopy(relative_lower));
    if (found == g_state.overlay.end())
        return false;
    host_path = found->second;
    return true;
}

bool modsNo2RegenEnabled() {
    return g_state.no2_regen;
}

float modsNo2RegenRate() {
    return g_state.no2_regen_rate;
}

int modsRubberbandMode() {
    return g_state.rubberband_mode;
}

bool modsUniqueVisualsEnabled() {
    return g_state.unique_visuals;
}

bool modsFeLightsEnabled() {
    return g_state.fe_lights;
}

bool modsDragSteeringEnabled() {
    return g_state.drag_steering;
}

} // namespace nfsu2

extern "C" void nfs_mods_tick(void) {
    nfsu2::modsTick();
}

extern "C" void nfs_mods_tick_flow(uint32_t flow) {
    nfsu2::modsTick(flow);
}

extern "C" int nfs_mods_rubberband_mode(void) {
    return nfsu2::modsRubberbandMode();
}

extern "C" int nfs_mods_unique_visuals_enabled(void) {
    return nfsu2::modsUniqueVisualsEnabled() ? 1 : 0;
}

extern "C" int nfs_mods_fe_lights_enabled(void) {
    return nfsu2::modsFeLightsEnabled() ? 1 : 0;
}

extern "C" int nfs_mods_drag_steering_enabled(void) {
    return nfsu2::modsDragSteeringEnabled() ? 1 : 0;
}
