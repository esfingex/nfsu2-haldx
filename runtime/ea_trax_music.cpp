// SPDX-License-Identifier: MIT
#include "ea_trax_music.h"

#include "ea_music.h"
#include "flac_decoder.h"
#include "runtime_log.h"
#include "soundtrack_catalog.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

using namespace nfsu2;

namespace {
constexpr size_t kSongCount = 27;

enum class DecodeState { None, Decoding, Ready, Failed };

struct EaTraxState {
    std::mutex mutex;
    std::condition_variable cv;
    bool active = false;
    bool stop = false;
    bool fallbackOriginal = true;
    bool muteOriginal = false;
    std::string gameRoot;
    std::array<std::string, kSongCount> paths;
    std::array<bool, kSongCount> hasFlac{};
    int currentTrack = -1;
    uint32_t generation = 0;
    uint32_t requestSerial = 0;
    uint32_t handledSerial = 0;
    uint32_t requestGeneration = 0;
    int requestTrack = -1;
    DecodeState state = DecodeState::None;
    DecodedAudio audio;
    double position[2] = {0.0, 0.0};
    std::thread worker;
};

EaTraxState g_state;

std::string lowerCopy(std::string value) {
    for (char& c : value)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return value;
}

void workerLoop() {
    std::unique_lock<std::mutex> lock(g_state.mutex);
    while (!g_state.stop) {
        g_state.cv.wait(
            lock, [] { return g_state.stop || g_state.requestSerial != g_state.handledSerial; });
        if (g_state.stop)
            break;
        g_state.handledSerial = g_state.requestSerial;
        const uint32_t generation = g_state.requestGeneration;
        const int index = g_state.requestTrack;
        std::string path;
        const std::string gameRoot = g_state.gameRoot;
        const bool fallbackOriginal = g_state.fallbackOriginal;
        if (index >= 0 && size_t(index) < kSongCount && g_state.hasFlac[size_t(index)])
            path = g_state.paths[size_t(index)];
        lock.unlock();
        DecodedAudio decoded;
        std::string error;
        bool ok = false;
        if (!path.empty()) {
            ok = decodeFlacFile(path, decoded, error);
            if (!ok)
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Music",
                                "native EA Trax cannot decode '%s': %s", path.c_str(),
                                error.c_str());
        } else if (fallbackOriginal && !gameRoot.empty() && index >= 0 &&
                   size_t(index) < kSongCount) {
            ok = decodeOriginalSoundtrack(gameRoot, index, decoded, error);
            if (!ok)
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Music",
                                "native EA Trax original fallback #%d failed: %s", index,
                                error.c_str());
        }
        lock.lock();
        if (g_state.stop)
            break;
        if (generation != g_state.generation)
            continue;
        if (ok) {
            g_state.audio = std::move(decoded);
            g_state.position[0] = 0.0;
            g_state.position[1] = 0.0;
            g_state.state = DecodeState::Ready;
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music",
                            "native EA Trax feeding '%s' (%u Hz, %u frames) for #%d", path.c_str(),
                            g_state.audio.sample_rate, g_state.audio.frames, index);
        } else {
            g_state.state = DecodeState::Failed;
        }
    }
}

} // namespace

extern "C" int nfs_ea_trax_start(const char* directory, int fallback_original,
                                 const char* game_root) {
    nfs_ea_trax_shutdown();
    if (directory == nullptr || *directory == '\0')
        return 0;
    std::vector<std::string> files;
    std::error_code ec;
    const std::filesystem::path root(directory);
    if (!std::filesystem::is_directory(root, ec))
        return 0;
    for (std::filesystem::recursive_directory_iterator it(root, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (!it->is_regular_file(ec))
            continue;
        const auto& path = it->path();
        if (lowerCopy(path.extension().string()) != ".flac")
            continue;
        files.push_back(path.string());
    }
    if (ec || files.empty())
        return 0;
    std::sort(files.begin(), files.end(), [](const std::string& a, const std::string& b) {
        return lowerCopy(a) < lowerCopy(b);
    });
    std::array<std::string, kSongCount> mapped;
    std::array<bool, kSongCount> has{};
    size_t count = 0;
    for (const auto& path : files) {
        FlacMetadata metadata;
        std::string ignored;
        (void)readFlacMetadata(path, metadata, ignored);
        const SoundtrackTrack* track = matchSoundtrackTrack(metadata, path);
        if (!track || track->index < 0 || size_t(track->index) >= kSongCount)
            continue;
        if (!has[size_t(track->index)]) {
            has[size_t(track->index)] = true;
            mapped[size_t(track->index)] = path;
            ++count;
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music", "native EA Trax maps '%s' -> #%d [%s]",
                            path.c_str(), track->index,
                            track->category == SoundtrackCategory::Frontend ? "FE" : "IG");
        }
    }
    if (!count)
        return 0;
    std::lock_guard<std::mutex> lock(g_state.mutex);
    g_state.paths = std::move(mapped);
    g_state.hasFlac = has;
    g_state.fallbackOriginal = fallback_original != 0;
    g_state.gameRoot = game_root != nullptr ? game_root : "";
    g_state.muteOriginal = false;
    g_state.currentTrack = -1;
    g_state.state = DecodeState::None;
    g_state.audio = {};
    g_state.position[0] = g_state.position[1] = 0.0;
    g_state.generation = 0;
    g_state.requestSerial = 0;
    g_state.handledSerial = 0;
    g_state.requestGeneration = 0;
    g_state.requestTrack = -1;
    g_state.stop = false;
    g_state.active = true;
    g_state.worker = std::thread(workerLoop);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music",
                    "native EA Trax enabled: %zu FLAC track(s), fallback_original=%d", count,
                    int(g_state.fallbackOriginal));
    return 1;
}

extern "C" void nfs_ea_trax_shutdown() {
    std::thread worker;
    {
        std::lock_guard<std::mutex> lock(g_state.mutex);
        if (!g_state.active && !g_state.worker.joinable()) {
            g_state.muteOriginal = false;
            g_state.audio = {};
            g_state.state = DecodeState::None;
            g_state.currentTrack = -1;
            return;
        }
        g_state.active = false;
        g_state.stop = true;
        g_state.cv.notify_all();
        worker = std::move(g_state.worker);
    }
    if (worker.joinable())
        worker.join();
    std::lock_guard<std::mutex> lock(g_state.mutex);
    g_state.stop = false;
    g_state.audio = {};
    g_state.state = DecodeState::None;
    g_state.hasFlac.fill(false);
    g_state.paths = {};
    g_state.currentTrack = -1;
    g_state.muteOriginal = false;
    g_state.gameRoot.clear();
    ++g_state.generation;
}

extern "C" void nfs_ea_trax_on_song_start(uint32_t index) {
    std::lock_guard<std::mutex> lock(g_state.mutex);
    if (!g_state.active)
        return;
    g_state.currentTrack = index < kSongCount ? int(index) : -1;
    ++g_state.generation;
    g_state.audio = {};
    g_state.position[0] = g_state.position[1] = 0.0;
    g_state.state = DecodeState::None;
    if (g_state.currentTrack >= 0 && g_state.hasFlac[size_t(g_state.currentTrack)]) {
        g_state.state = DecodeState::Decoding;
        g_state.requestTrack = g_state.currentTrack;
        g_state.requestGeneration = g_state.generation;
        ++g_state.requestSerial;
        g_state.cv.notify_all();
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music", "native EA Trax song #%d -> %s",
                        g_state.currentTrack, g_state.paths[size_t(g_state.currentTrack)].c_str());
    } else if (g_state.currentTrack >= 0 && g_state.fallbackOriginal &&
               !g_state.gameRoot.empty()) {
        // Decode the original track on the host worker instead of letting the
        // lifted EALayer3 reader run heavy guest code during gameplay.
        g_state.state = DecodeState::Decoding;
        g_state.requestTrack = g_state.currentTrack;
        g_state.requestGeneration = g_state.generation;
        ++g_state.requestSerial;
        g_state.cv.notify_all();
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music",
                        "native EA Trax song #%d -> original fallback (host decode)",
                        g_state.currentTrack);
    } else {
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music", "native EA Trax song #%d -> %s",
                        g_state.currentTrack,
                        g_state.fallbackOriginal ? "original game audio" : "silence");
    }
}

extern "C" void nfs_ea_trax_on_song_stop() {
    std::lock_guard<std::mutex> lock(g_state.mutex);
    if (!g_state.active)
        return;
    ++g_state.generation;
    g_state.currentTrack = -1;
    g_state.audio = {};
    g_state.state = DecodeState::None;
    g_state.position[0] = g_state.position[1] = 0.0;
}

extern "C" int nfs_ea_trax_fill_side(int side, uint32_t frames, float* out, uint32_t mixer_rate,
                                     int paused, float scale) {
    if (!out || frames == 0)
        return 0;
    std::lock_guard<std::mutex> lock(g_state.mutex);
    if (!g_state.active)
        return 0;
    const bool trackIndexValid = g_state.currentTrack >= 0 &&
                                 size_t(g_state.currentTrack) < kSongCount;
    const bool fallbackHost =
        g_state.fallbackOriginal && !g_state.gameRoot.empty() && trackIndexValid;
    const bool hasCurrent =
        trackIndexValid &&
        (g_state.hasFlac[size_t(g_state.currentTrack)] || fallbackHost);
    if (!hasCurrent) {
        if (g_state.fallbackOriginal)
            return 0;
        std::fill(out, out + frames, 0.0f);
        return 1;
    }
    if (g_state.state == DecodeState::Decoding || g_state.state == DecodeState::None) {
        std::fill(out, out + frames, 0.0f);
        return 1;
    }
    if (g_state.state == DecodeState::Failed) {
        if (g_state.fallbackOriginal)
            return 0;
        std::fill(out, out + frames, 0.0f);
        return 1;
    }
    if (paused) {
        std::fill(out, out + frames, 0.0f);
        return 1;
    }
    if (side < 0 || side > 1)
        return 0;
    if (mixer_rate < 11025 || mixer_rate > 48000)
        mixer_rate = 44100;
    const auto& audio = g_state.audio;
    if (audio.sample_rate == 0 || audio.frames == 0 || audio.pcm.empty()) {
        std::fill(out, out + frames, 0.0f);
        return 1;
    }
    const auto* pcm = reinterpret_cast<const int16_t*>(audio.pcm.data());
    const uint32_t total = audio.frames;
    double& position = g_state.position[side];
    const double last = total > 1 ? double(total - 1) : 0.0;
    if (position >= last) {
        std::fill(out, out + frames, 0.0f);
        return 1;
    }
    const double step = double(audio.sample_rate) / double(mixer_rate);
    for (uint32_t i = 0; i < frames; ++i) {
        if (position >= last) {
            std::fill(out + i, out + frames, 0.0f);
            break;
        }
        const size_t a = size_t(position);
        const double fraction = position - double(a);
        const size_t b = std::min(a + 1, size_t(total - 1));
        const float s0 = float(pcm[a * 2 + size_t(side)]) * scale;
        const float s1 = float(pcm[b * 2 + size_t(side)]) * scale;
        out[i] = s0 + (s1 - s0) * float(fraction);
        position += step;
    }
    return 1;
}

extern "C" int nfs_ea_trax_active() {
    std::lock_guard<std::mutex> lock(g_state.mutex);
    return g_state.active ? 1 : 0;
}

extern "C" int nfs_ea_trax_fallback_original() {
    std::lock_guard<std::mutex> lock(g_state.mutex);
    return g_state.fallbackOriginal ? 1 : 0;
}

extern "C" void nfs_ea_trax_set_original_muted(int muted) {
    std::lock_guard<std::mutex> lock(g_state.mutex);
    g_state.muteOriginal = muted != 0;
}

extern "C" int nfs_ea_trax_original_muted() {
    std::lock_guard<std::mutex> lock(g_state.mutex);
    return g_state.muteOriginal ? 1 : 0;
}
