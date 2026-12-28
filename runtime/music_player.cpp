// SPDX-License-Identifier: MIT
// Custom FLAC playlist mod. Tracks are decoded by a worker thread and played
// through the same PCM mixer as the game's DirectSound voices. When enabled,
// FLAC files are mapped to the NFSU2 EA Trax catalog and FE/IG playlists are
// selected from the game flow.
#include "music_player.h"

#include "audio_bus.h"
#include "flac_decoder.h"
#include "runtime_log.h"
#include "soundtrack_catalog.h"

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

constexpr uint32_t kFlowFrontend = 3u;
constexpr uint32_t kFlowGameplay = 6u;

struct MusicState {
    std::mutex mutex;
    std::condition_variable cv;
    bool active = false;
    bool stop = false;
    bool workerDone = false;
    MusicConfig config;
    std::vector<std::string> playlists[2]; // 0 = FE, 1 = IG
    std::vector<std::string> allPlaylist;
    bool mapped = false;
    int activeContext = 0;
    size_t nextIndex[2] = {0, 0};
    size_t nextIndexAll = 0;
    uint32_t contextGeneration = 0;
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

void shuffleList(std::vector<std::string>& list) {
    if (list.size() > 1)
        std::shuffle(list.begin(), list.end(), g_music.rng);
}

void workerLoop() {
    std::unique_lock<std::mutex> lock(g_music.mutex);
    size_t consecutiveFailures = 0;
    while (!g_music.stop) {
        g_music.cv.wait(lock, [] {
            return g_music.stop || g_music.ready.size() < g_music.prefetchLimit;
        });
        if (g_music.stop)
            break;
        auto& list =
            g_music.mapped ? g_music.playlists[g_music.activeContext] : g_music.allPlaylist;
        if (list.empty()) {
            const uint32_t generation = g_music.contextGeneration;
            g_music.cv.wait(lock, [&] {
                return g_music.stop || g_music.contextGeneration != generation;
            });
            continue;
        }
        size_t& index = g_music.mapped ? g_music.nextIndex[g_music.activeContext]
                                       : g_music.nextIndexAll;
        if (index >= list.size()) {
            if (g_music.config.loop) {
                index = 0;
                if (g_music.config.shuffle) {
                    if (g_music.mapped)
                        shuffleList(g_music.playlists[g_music.activeContext]);
                    else
                        shuffleList(g_music.allPlaylist);
                }
            } else {
                const uint32_t generation = g_music.contextGeneration;
                g_music.cv.wait(lock, [&] {
                    return g_music.stop || g_music.contextGeneration != generation;
                });
                continue;
            }
        }
        const std::string path = list[index++];
        const uint32_t generation = g_music.contextGeneration;
        const size_t listSize = list.size();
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
        if (generation != g_music.contextGeneration)
            continue; // context switched while this file was decoding
        if (ok) {
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music", "queued '%s' (%u Hz, %u frames)",
                            path.c_str(), audio.sample_rate, audio.frames);
            g_music.ready.push_back(std::move(audio));
            consecutiveFailures = 0;
            g_music.cv.notify_all();
        } else if (++consecutiveFailures >= listSize) {
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Music",
                            "no playable FLAC tracks in this playlist (%zu attempted)", listSize);
            const uint32_t waitGeneration = generation;
            g_music.cv.wait(lock, [&] {
                return g_music.stop || g_music.contextGeneration != waitGeneration;
            });
            consecutiveFailures = 0;
        }
    }
    g_music.workerDone = true;
    g_music.cv.notify_all();
}

} // namespace

void musicModStart(const MusicConfig& config) {
    musicModShutdown();

    std::vector<std::string> allPaths;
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
        allPaths.push_back(path.string());
    }
    if (ec) {
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Music", "error scanning '%s': %s",
                        config.directory.c_str(), ec.message().c_str());
        return;
    }
    std::sort(allPaths.begin(), allPaths.end(), [](const std::string& a, const std::string& b) {
        return lowerCopy(a) < lowerCopy(b);
    });
    if (allPaths.empty()) {
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Music", "no .flac files found in %s",
                        config.directory.c_str());
        return;
    }

    struct MatchedTrack {
        int catalogIndex = -1;
        bool frontend = false;
        std::string path;
        std::string title;
        std::string artist;
    };
    std::vector<MatchedTrack> matched;
    std::vector<std::string> extras;
    if (config.map_soundtrack) {
        for (const auto& path : allPaths) {
            FlacMetadata metadata;
            std::string error;
            (void)readFlacMetadata(path, metadata, error);
            const SoundtrackTrack* track = matchSoundtrackTrack(metadata, path);
            if (track != nullptr) {
                matched.push_back({track->index, track->category == SoundtrackCategory::Frontend,
                                   path, track->title, track->artist});
            } else {
                extras.push_back(path);
            }
        }
        std::sort(matched.begin(), matched.end(),
                  [](const MatchedTrack& a, const MatchedTrack& b) {
                      if (a.catalogIndex != b.catalogIndex)
                          return a.catalogIndex < b.catalogIndex;
                      return lowerCopy(a.path) < lowerCopy(b.path);
                  });
    }

    std::lock_guard<std::mutex> lock(g_music.mutex);
    g_music.config = config;
    g_music.config.volume = std::clamp(config.volume, 0.0f, 1.0f);
    if (!(g_music.config.volume >= 0.0f) || g_music.config.volume > 1.0f)
        g_music.config.volume = kDefaultVolume;
    if (g_music.config.shuffle)
        g_music.rng.seed(std::random_device{}());
    g_music.playlists[0].clear();
    g_music.playlists[1].clear();
    g_music.allPlaylist.clear();
    g_music.mapped = !matched.empty();
    if (g_music.mapped) {
        for (const auto& item : matched) {
            const int context = item.frontend ? 0 : 1;
            g_music.playlists[context].push_back(item.path);
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music",
                            "mapped '%s' -> #%d [%s] %s - %s", item.path.c_str(),
                            item.catalogIndex, item.frontend ? "FE" : "IG", item.artist.c_str(),
                            item.title.c_str());
        }
        for (const auto& path : extras) {
            g_music.playlists[0].push_back(path);
            g_music.playlists[1].push_back(path);
        }
        if (g_music.config.shuffle) {
            shuffleList(g_music.playlists[0]);
            shuffleList(g_music.playlists[1]);
        }
        g_music.activeContext = g_music.playlists[0].empty() ? 1 : 0;
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music",
                        "soundtrack map: %zu mapped, %zu extra; FE=%zu IG=%zu", matched.size(),
                        extras.size(), g_music.playlists[0].size(), g_music.playlists[1].size());
    } else {
        g_music.allPlaylist = std::move(allPaths);
        if (g_music.config.shuffle)
            shuffleList(g_music.allPlaylist);
        g_music.activeContext = 0;
    }
    g_music.nextIndex[0] = 0;
    g_music.nextIndex[1] = 0;
    g_music.nextIndexAll = 0;
    g_music.contextGeneration = 0;
    g_music.ready.clear();
    g_music.stop = false;
    g_music.workerDone = false;
    g_music.active = true;
    g_music.worker = std::thread(workerLoop);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music",
                    "playlist ready: %zu track(s), volume=%.2f loop=%d shuffle=%d map=%d",
                    g_music.mapped ? g_music.playlists[0].size() + g_music.playlists[1].size()
                                   : g_music.allPlaylist.size(),
                    g_music.config.volume, int(g_music.config.loop), int(g_music.config.shuffle),
                    int(g_music.mapped));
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
        g_music.playlists[0].clear();
        g_music.playlists[1].clear();
        g_music.allPlaylist.clear();
        g_music.nextIndex[0] = 0;
        g_music.nextIndex[1] = 0;
        g_music.nextIndexAll = 0;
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

void musicModTick(uint32_t flow) {
    std::shared_ptr<PcmVoice> toRemove;
    std::shared_ptr<PcmVoice> toAdd;
    uint32_t rate = 0;
    uint32_t frames = 0;
    {
        std::lock_guard<std::mutex> lock(g_music.mutex);
        if (!g_music.active)
            return;
        if (g_music.mapped && flow != 0xffffffffu) {
            int desired = g_music.activeContext;
            if (flow == kFlowFrontend)
                desired = 0;
            else if (flow == kFlowGameplay)
                desired = 1;
            if (desired != g_music.activeContext && !g_music.playlists[desired].empty()) {
                g_music.activeContext = desired;
                ++g_music.contextGeneration;
                g_music.ready.clear();
                if (g_music.current) {
                    toRemove = std::move(g_music.current);
                    g_music.current.reset();
                }
                g_music.cv.notify_all();
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music", "context -> %s",
                                desired == 0 ? "FE" : "IG");
            }
        }
        if (!g_music.current ||
            !g_music.current->playing.load(std::memory_order_relaxed)) {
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
