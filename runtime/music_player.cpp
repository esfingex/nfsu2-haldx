// SPDX-License-Identifier: MIT
// Custom FLAC playlist mod. Tracks are decoded by a worker thread and played
// through the same PCM mixer as the game's DirectSound voices. FLAC files can
// be mapped to the NFSU2 EA Trax catalog; missing catalog tracks fall back to
// the original EALayer3 stream from the user's SDATA/sdat.viv.
#include "music_player.h"

#include "audio_bus.h"
#include "ea_music.h"
#include "flac_decoder.h"
#include "runtime_log.h"
#include "soundtrack_catalog.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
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
constexpr size_t kSongCount = 27;

struct PlaylistItem {
    std::string path;
    int original_track = -1;
};

struct MusicState {
    std::mutex mutex;
    std::condition_variable cv;
    bool active = false;
    bool stop = false;
    bool workerDone = false;
    MusicConfig config;
    std::vector<PlaylistItem> playlists[2]; // 0 = FE, 1 = IG
    std::vector<PlaylistItem> allPlaylist;
    std::vector<PlaylistItem> randomPlaylist;
    bool mapped = false;
    bool randomMode = false;
    int activeContext = 0;
    size_t nextIndex[2] = {0, 0};
    size_t nextIndexAll = 0;
    size_t nextIndexRandom = 0;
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

void shuffleItems(std::vector<PlaylistItem>& list) {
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
        auto& list = g_music.randomMode
                         ? g_music.randomPlaylist
                         : (g_music.mapped ? g_music.playlists[g_music.activeContext]
                                           : g_music.allPlaylist);
        if (list.empty()) {
            const uint32_t generation = g_music.contextGeneration;
            g_music.cv.wait(lock, [&] {
                return g_music.stop || g_music.contextGeneration != generation;
            });
            continue;
        }
        size_t& index = g_music.randomMode
                            ? g_music.nextIndexRandom
                            : (g_music.mapped ? g_music.nextIndex[g_music.activeContext]
                                              : g_music.nextIndexAll);
        if (index >= list.size()) {
            if (g_music.config.loop) {
                index = 0;
                if (g_music.randomMode) {
                    shuffleItems(g_music.randomPlaylist);
                } else if (g_music.config.shuffle) {
                    if (g_music.mapped)
                        shuffleItems(g_music.playlists[g_music.activeContext]);
                    else
                        shuffleItems(g_music.allPlaylist);
                }
            } else {
                const uint32_t generation = g_music.contextGeneration;
                g_music.cv.wait(lock, [&] {
                    return g_music.stop || g_music.contextGeneration != generation;
                });
                continue;
            }
        }
        const PlaylistItem item = list[index++];
        const uint32_t generation = g_music.contextGeneration;
        const size_t listSize = list.size();
        const std::string label =
            item.original_track >= 0 ? ("original#" + std::to_string(item.original_track))
                                     : item.path;
        lock.unlock();
        DecodedAudio audio;
        std::string error;
        const bool ok = item.original_track >= 0
                            ? decodeOriginalSoundtrack(g_music.config.game_root,
                                                       item.original_track, audio, error)
                            : decodeFlacFile(item.path, audio, error);
        if (!ok)
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Music", "cannot decode '%s': %s",
                            label.c_str(), error.c_str());
        lock.lock();
        if (g_music.stop)
            break;
        if (generation != g_music.contextGeneration)
            continue; // context switched while this file was decoding
        if (ok) {
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music", "queued '%s' (%u Hz, %u frames)",
                            label.c_str(), audio.sample_rate, audio.frames);
            g_music.ready.push_back(std::move(audio));
            consecutiveFailures = 0;
            g_music.cv.notify_all();
        } else if (++consecutiveFailures >= listSize) {
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Music",
                            "no playable tracks in this playlist (%zu attempted)", listSize);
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

    bool fallbackAvailable = false;
#ifdef NFS_HAVE_MPG123
    if (config.fallback_original && !config.game_root.empty()) {
        std::error_code vivError;
        fallbackAvailable = std::filesystem::is_regular_file(
            std::filesystem::path(config.game_root) / "SDATA" / "sdat.viv", vivError);
    }
    if (config.fallback_original && matched.empty() == false && !fallbackAvailable)
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2-Music",
                        "original soundtrack fallback unavailable (missing game root or SDATA/sdat.viv)");
#endif

    std::lock_guard<std::mutex> lock(g_music.mutex);
    g_music.config = config;
    g_music.config.volume = std::clamp(config.volume, 0.0f, 1.0f);
    if (!(g_music.config.volume >= 0.0f) || g_music.config.volume > 1.0f)
        g_music.config.volume = kDefaultVolume;
    if (g_music.config.shuffle || config.random)
        g_music.rng.seed(std::random_device{}());
    g_music.playlists[0].clear();
    g_music.playlists[1].clear();
    g_music.allPlaylist.clear();
    g_music.randomPlaylist.clear();
    g_music.mapped = false;
    g_music.randomMode = config.random;
    size_t mappedFlac = 0;
    size_t mappedFallback = 0;
    if (!matched.empty()) {
        g_music.mapped = true;
        std::array<int, kSongCount> chosen;
        chosen.fill(-1);
        std::vector<std::string> duplicateExtras;
        for (size_t i = 0; i < matched.size(); ++i) {
            const auto& item = matched[i];
            if (item.catalogIndex < 0 || size_t(item.catalogIndex) >= kSongCount)
                continue;
            if (chosen[size_t(item.catalogIndex)] < 0) {
                chosen[size_t(item.catalogIndex)] = int(i);
            } else {
                duplicateExtras.push_back(item.path);
            }
        }
        for (auto& extra : duplicateExtras)
            extras.push_back(std::move(extra));
        std::sort(extras.begin(), extras.end(),
                  [](const std::string& a, const std::string& b) {
                      return lowerCopy(a) < lowerCopy(b);
                  });
        std::vector<PlaylistItem> catalogItems;
        for (size_t idx = 0; idx < kSongCount; ++idx) {
            const auto& entry = soundtrackTracks()[idx];
            const int context = entry.category == SoundtrackCategory::Frontend ? 0 : 1;
            if (chosen[idx] >= 0) {
                const auto& item = matched[size_t(chosen[idx])];
                PlaylistItem playlistItem;
                playlistItem.path = item.path;
                g_music.playlists[context].push_back(playlistItem);
                catalogItems.push_back(playlistItem);
                ++mappedFlac;
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music",
                                "mapped '%s' -> #%d [%s] %s - %s", item.path.c_str(),
                                item.catalogIndex, context == 0 ? "FE" : "IG",
                                item.artist.c_str(), item.title.c_str());
            } else if (fallbackAvailable) {
                PlaylistItem playlistItem;
                playlistItem.original_track = int(idx);
                g_music.playlists[context].push_back(playlistItem);
                catalogItems.push_back(playlistItem);
                ++mappedFallback;
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music",
                                "fallback original #%d [%s] %s - %s", int(idx),
                                context == 0 ? "FE" : "IG", entry.artist, entry.title);
            }
        }
        for (const auto& path : extras) {
            PlaylistItem extra;
            extra.path = path;
            g_music.playlists[0].push_back(extra);
            g_music.playlists[1].push_back(extra);
        }
        g_music.randomPlaylist = catalogItems;
        for (const auto& path : extras) {
            PlaylistItem extra;
            extra.path = path;
            g_music.randomPlaylist.push_back(extra);
        }
        if (g_music.config.shuffle) {
            shuffleItems(g_music.playlists[0]);
            shuffleItems(g_music.playlists[1]);
        }
        if (g_music.randomMode)
            shuffleItems(g_music.randomPlaylist);
        g_music.activeContext = g_music.playlists[0].empty() ? 1 : 0;
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music",
                        "soundtrack map: %zu FLAC, %zu original fallback, %zu extra; FE=%zu IG=%zu",
                        mappedFlac, mappedFallback, extras.size(), g_music.playlists[0].size(),
                        g_music.playlists[1].size());
    } else {
        for (const auto& path : allPaths) {
            PlaylistItem item;
            item.path = path;
            g_music.allPlaylist.push_back(item);
        }
        if (g_music.randomMode) {
            g_music.randomPlaylist = g_music.allPlaylist;
            shuffleItems(g_music.randomPlaylist);
        } else if (g_music.config.shuffle) {
            shuffleItems(g_music.allPlaylist);
        }
        g_music.activeContext = 0;
    }
    g_music.nextIndex[0] = 0;
    g_music.nextIndex[1] = 0;
    g_music.nextIndexAll = 0;
    g_music.nextIndexRandom = 0;
    g_music.contextGeneration = 0;
    g_music.ready.clear();
    g_music.stop = false;
    g_music.workerDone = false;
    g_music.active = true;
    g_music.worker = std::thread(workerLoop);
    const size_t activeCount =
        g_music.randomMode
            ? g_music.randomPlaylist.size()
            : (g_music.mapped ? g_music.playlists[0].size() + g_music.playlists[1].size()
                              : g_music.allPlaylist.size());
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2-Music",
                    "playlist ready: %zu track(s), volume=%.2f loop=%d shuffle=%d map=%d "
                    "fallback=%d random=%d",
                    activeCount, g_music.config.volume, int(g_music.config.loop),
                    int(g_music.config.shuffle), int(g_music.mapped), int(fallbackAvailable),
                    int(g_music.randomMode));
}

bool musicModActive() {
    std::lock_guard<std::mutex> lock(g_music.mutex);
    return g_music.active;
}

MusicPlayerStatus musicModStatus() {
    std::lock_guard<std::mutex> lock(g_music.mutex);
    MusicPlayerStatus status;
    status.active = g_music.active;
    status.mapped = g_music.mapped;
    status.random = g_music.randomMode;
    status.context = (g_music.mapped && !g_music.randomMode) ? g_music.activeContext : -1;
    status.playing =
        g_music.current && g_music.current->playing.load(std::memory_order_relaxed);
    status.ready = static_cast<uint32_t>(g_music.ready.size());
    return status;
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
        g_music.randomPlaylist.clear();
        g_music.nextIndex[0] = 0;
        g_music.nextIndex[1] = 0;
        g_music.nextIndexAll = 0;
        g_music.nextIndexRandom = 0;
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
        if (g_music.mapped && !g_music.randomMode && flow != 0xffffffffu) {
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
