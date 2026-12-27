// SPDX-License-Identifier: MIT
#include "music_player.h"

#include "audio_bus.h"
#include "flac_decoder.h"
#include "runtime_log.h"

#include <algorithm>
#include <cctype>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace nfsu2 {
namespace {

struct MusicState {
    std::mutex mutex;
    std::condition_variable cv;
    bool active = false;
    bool stop = false;
    bool workerDone = false;
    MusicConfig config;
    std::vector<std::string> playlist;
    size_t nextIndex = 0;
    std::deque<DecodedAudio> ready;
    std::shared_ptr<PcmVoice> current;
    std::thread worker;
    std::mt19937 rng;
    size_t prefetchLimit = 1;
};

MusicState g_music;
constexpr float kDefaultVolume = 0.8f;

std::string lowerCopy(std::string value) {
    for (char& c : value)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return value;
}

void workerLoop() {
    std::unique_lock<std::mutex> lock(g_music.mutex);
    const size_t total = g_music.playlist.size();
    size_t consecutiveFailures = 0;
    while (!g_music.stop) {
        g_music.cv.wait(lock, [] {
            return g_music.stop || g_music.ready.size() < g_music.prefetchLimit;
        });
        if (g_music.stop)
            break;
        if (g_music.nextIndex >= g_music.playlist.size()) {
            if (!g_music.config.loop)
                break;
            g_music.nextIndex = 0;
            if (g_music.config.shuffle && g_music.playlist.size() > 1)
                std::shuffle(g_music.playlist.begin(), g_music.playlist.end(), g_music.rng);
        }
        const std::string path = g_music.playlist[g_music.nextIndex++];
        lock.unlock();
        DecodedAudio audio;
        std::string error;
        const bool ok = decodeFlacFile(path, audio, error);
        if (!ok)
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Music", "cannot decode '%s': %s",
                            path.c_str(), error.c_str());
        lock.lock();
        if (g_music.stop)
            break;
        if (ok) {
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music", "queued '%s' (%u Hz, %u frames)",
                            path.c_str(), audio.sample_rate, audio.frames);
            g_music.ready.push_back(std::move(audio));
            consecutiveFailures = 0;
            g_music.cv.notify_all();
        } else if (++consecutiveFailures >= total) {
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Music",
                            "playlist has no playable FLAC tracks (%zu attempted)", total);
            break;
        }
    }
    g_music.workerDone = true;
    g_music.cv.notify_all();
}

} // namespace

void musicModStart(const MusicConfig& config) {
    musicModShutdown();

    std::vector<std::string> playlist;
    std::error_code ec;
    const std::filesystem::path root(config.directory);
    if (!std::filesystem::is_directory(root, ec)) {
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Music", "music directory not found: %s",
                        config.directory.c_str());
        return;
    }
    for (std::filesystem::recursive_directory_iterator it(root, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec))
            continue;
        const std::filesystem::path& path = it->path();
        if (lowerCopy(path.extension().string()) != ".flac")
            continue;
        playlist.push_back(path.string());
    }
    if (ec) {
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Music", "error scanning '%s': %s",
                        config.directory.c_str(), ec.message().c_str());
        return;
    }
    std::sort(playlist.begin(), playlist.end(), [](const std::string& a, const std::string& b) {
        return lowerCopy(a) < lowerCopy(b);
    });
    if (playlist.empty()) {
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Music", "no .flac files found in %s",
                        config.directory.c_str());
        return;
    }

    std::lock_guard<std::mutex> lock(g_music.mutex);
    g_music.config = config;
    g_music.config.volume = std::clamp(config.volume, 0.0f, 1.0f);
    if (!(g_music.config.volume >= 0.0f) || g_music.config.volume > 1.0f)
        g_music.config.volume = kDefaultVolume;
    g_music.playlist = std::move(playlist);
    if (g_music.config.shuffle && g_music.playlist.size() > 1) {
        g_music.rng.seed(std::random_device{}());
        std::shuffle(g_music.playlist.begin(), g_music.playlist.end(), g_music.rng);
    }
    g_music.nextIndex = 0;
    g_music.ready.clear();
    g_music.stop = false;
    g_music.workerDone = false;
    g_music.active = true;
    g_music.worker = std::thread(workerLoop);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music",
                    "playlist ready: %zu track(s), volume=%.2f loop=%d shuffle=%d",
                    g_music.playlist.size(), g_music.config.volume, int(g_music.config.loop),
                    int(g_music.config.shuffle));
}

void musicModShutdown() {
    std::thread worker;
    std::shared_ptr<PcmVoice> current;
    {
        std::lock_guard<std::mutex> lock(g_music.mutex);
        if (!g_music.active && !g_music.worker.joinable() && !g_music.current) {
            g_music.stop = false;
            g_music.workerDone = false;
            return;
        }
        g_music.stop = true;
        g_music.active = false;
        g_music.cv.notify_all();
        worker = std::move(g_music.worker);
        current = std::move(g_music.current);
        g_music.ready.clear();
        g_music.playlist.clear();
        g_music.nextIndex = 0;
    }
    if (worker.joinable())
        worker.join();
    if (current)
        audioBusRemoveVoice(current);
    {
        std::lock_guard<std::mutex> lock(g_music.mutex);
        g_music.stop = false;
        g_music.workerDone = false;
    }
}

void musicModTick() {
    std::shared_ptr<PcmVoice> toRemove;
    std::shared_ptr<PcmVoice> toAdd;
    std::string path;
    uint32_t rate = 0;
    uint32_t frames = 0;
    {
        std::lock_guard<std::mutex> lock(g_music.mutex);
        if (!g_music.active)
            return;
        if (g_music.current &&
            g_music.current->playing.load(std::memory_order_relaxed)) {
            return;
        }
        if (g_music.current) {
            toRemove = std::move(g_music.current);
            g_music.current.reset();
        }
        if (!g_music.ready.empty()) {
            DecodedAudio audio = std::move(g_music.ready.front());
            g_music.ready.pop_front();
            rate = audio.sample_rate;
            frames = audio.frames;
            auto voice = std::make_shared<PcmVoice>();
            voice->channels = 2;
            voice->bits = 16;
            voice->rate = audio.sample_rate;
            voice->frequency.store(audio.sample_rate, std::memory_order_relaxed);
            voice->samples = std::move(audio.pcm);
            const float gain = std::clamp(g_music.config.volume, 0.0f, 1.0f);
            voice->left.store(gain, std::memory_order_relaxed);
            voice->right.store(gain, std::memory_order_relaxed);
            voice->loop.store(false, std::memory_order_relaxed);
            voice->position.store(0.0, std::memory_order_relaxed);
            voice->playing.store(true, std::memory_order_relaxed);
            g_music.current = voice;
            toAdd = std::move(voice);
            g_music.cv.notify_all();
        }
    }
    if (toRemove)
        audioBusRemoveVoice(toRemove);
    if (toAdd) {
        if (audioBusAddVoice(toAdd)) {
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music",
                            "playing track (%u Hz, %u frames, stereo 16-bit)", rate, frames);
        } else {
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Music",
                            "audio mixer rejected custom music voice");
            std::lock_guard<std::mutex> lock(g_music.mutex);
            if (g_music.current == toAdd)
                g_music.current.reset();
        }
    }
}

} // namespace nfsu2
