// SPDX-License-Identifier: MIT
// Standalone tests for the FLAC decoder and custom-music playlist mod.
#include "audio_bus.h"
#include "ea_music.h"
#include "ea_trax_music.h"
#include "flac_decoder.h"
#include "music_player.h"
#include "music_telemetry.h"
#include "soundtrack_catalog.h"

#include <FLAC/metadata.h>
#include <FLAC/stream_encoder.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace {

std::mutex g_audioMutex;
std::vector<std::shared_ptr<PcmVoice>> g_added;
std::vector<std::shared_ptr<PcmVoice>> g_removed;

bool waitForAdded(size_t count, int timeoutMs = 5000) {
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        nfsu2::musicModTick();
        {
            std::lock_guard<std::mutex> lock(g_audioMutex);
            if (g_added.size() >= count)
                return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

bool writeFlac(const std::filesystem::path& path, uint32_t channels, uint32_t sampleRate,
               const std::vector<int32_t>& interleaved, const std::string& title = "",
               const std::string& artist = "") {
    const uint32_t frames = static_cast<uint32_t>(interleaved.size() / channels);
    FLAC__StreamEncoder* encoder = FLAC__stream_encoder_new();
    if (!encoder)
        return false;
    FLAC__StreamMetadata* comments = nullptr;
    if (!title.empty() || !artist.empty()) {
        comments = FLAC__metadata_object_new(FLAC__METADATA_TYPE_VORBIS_COMMENT);
        if (!comments) {
            FLAC__stream_encoder_delete(encoder);
            return false;
        }
        auto append = [&](const char* key, const std::string& value) {
            if (value.empty())
                return true;
            FLAC__StreamMetadata_VorbisComment_Entry entry{};
            if (!FLAC__metadata_object_vorbiscomment_entry_from_name_value_pair(&entry, key,
                                                                                 value.c_str()))
                return false;
            if (!FLAC__metadata_object_vorbiscomment_append_comment(comments, entry, false)) {
                std::free(entry.entry);
                return false;
            }
            return true;
        };
        if (!append("TITLE", title) || !append("ARTIST", artist)) {
            FLAC__metadata_object_delete(comments);
            FLAC__stream_encoder_delete(encoder);
            return false;
        }
        FLAC__stream_encoder_set_metadata(encoder, &comments, 1);
    }
    FLAC__stream_encoder_set_channels(encoder, channels);
    FLAC__stream_encoder_set_bits_per_sample(encoder, 16);
    FLAC__stream_encoder_set_sample_rate(encoder, sampleRate);
    FLAC__stream_encoder_set_total_samples_estimate(encoder, frames);
    const FLAC__StreamEncoderInitStatus init =
        FLAC__stream_encoder_init_file(encoder, path.c_str(), nullptr, nullptr);
    if (init != FLAC__STREAM_ENCODER_INIT_STATUS_OK) {
        if (comments)
            FLAC__metadata_object_delete(comments);
        FLAC__stream_encoder_delete(encoder);
        return false;
    }
    const FLAC__bool ok =
        FLAC__stream_encoder_process_interleaved(encoder, interleaved.data(), frames);
    const FLAC__bool finish = FLAC__stream_encoder_finish(encoder);
    FLAC__stream_encoder_delete(encoder);
    if (comments)
        FLAC__metadata_object_delete(comments);
    return ok && finish;
}

int16_t pcmSample(const std::shared_ptr<PcmVoice>& voice, size_t index) {
    int16_t value = 0;
    if (voice && index * 2u + 1u < voice->samples.size())
        std::memcpy(&value, voice->samples.data() + index * 2u, 2);
    return value;
}

} // namespace

namespace nfsu2 {
bool audioBusAddVoice(const std::shared_ptr<PcmVoice>& voice) {
    std::lock_guard<std::mutex> lock(g_audioMutex);
    g_added.push_back(voice);
    return true;
}
void audioBusRemoveVoice(const std::shared_ptr<PcmVoice>& voice) {
    std::lock_guard<std::mutex> lock(g_audioMutex);
    g_removed.push_back(voice);
}
} // namespace nfsu2

int main() {
    {
        nfs_ea_trax_status ea{};
        ea.active = 1;
        ea.fallback_original = 1;
        ea.current_track = 6;
        ea.has_flac = 1;
        ea.decode_state = 2;
        ea.mapped_tracks = 25;
        nfsu2::MusicPlayerStatus player;
        char text[128];
        nfsu2::formatMusicTelemetry(ea, player, text, sizeof(text));
        if (std::strcmp(text, "music=ea trk=6 flc=1 st=ready fb=1 muted=0 map=25") != 0)
            return 51;
        ea.active = 0;
        ea.original_muted = 1;
        player.active = true;
        player.mapped = true;
        player.context = 0;
        player.playing = true;
        player.ready = 2;
        nfsu2::formatMusicTelemetry(ea, player, text, sizeof(text));
        if (std::strcmp(text,
                        "music=player trk=- flc=1 st=- ctx=FE play=1 ready=2 muted=1") != 0)
            return 52;
        player.active = false;
        ea.original_muted = 0;
        nfsu2::formatMusicTelemetry(ea, player, text, sizeof(text));
        if (std::strcmp(text, "music=game trk=- flc=0 st=- fb=1 muted=0") != 0)
            return 53;
    }
    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / ("nfsu2_music_test_" + std::to_string(unique));
    const std::filesystem::path musicDir = root / "music";
    std::error_code ec;
    std::filesystem::create_directories(musicDir / "nested", ec);
    if (ec)
        return 1;

    std::vector<int32_t> mono(800, 12345);
    std::vector<int32_t> stereo;
    stereo.reserve(600 * 2);
    for (uint32_t i = 0; i < 600; ++i) {
        stereo.push_back(-2345);
        stereo.push_back(6789);
    }
    const std::filesystem::path first = musicDir / "a.FLAC";
    const std::filesystem::path broken = musicDir / "abroken.flac";
    const std::filesystem::path second = musicDir / "nested" / "b.flac";
    if (!writeFlac(first, 1, 44100, mono) || !writeFlac(second, 2, 22050, stereo)) {
        std::filesystem::remove_all(root, ec);
        return 2;
    }
    {
        std::ofstream bad(broken, std::ios::binary | std::ios::trunc);
        bad << "not a flac file";
    }
    {
        std::ofstream ignored(musicDir / "notes.txt", std::ios::trunc);
        ignored << "ignored";
    }

    nfsu2::DecodedAudio decoded;
    std::string error;
    if (!nfsu2::decodeFlacFile(first.string(), decoded, error) || decoded.frames != 800 ||
        decoded.sample_rate != 44100 || decoded.pcm.size() != 800 * 4 ||
        error.empty() == false) {
        std::filesystem::remove_all(root, ec);
        return 3;
    }
    int16_t sample = 0;
    std::memcpy(&sample, decoded.pcm.data(), 2);
    if (sample != 12345) {
        std::filesystem::remove_all(root, ec);
        return 4;
    }
    if (nfsu2::decodeFlacFile(broken.string(), decoded, error) || error.empty()) {
        std::filesystem::remove_all(root, ec);
        return 5;
    }

    nfsu2::MusicConfig config;
    config.directory = musicDir.string();
    config.volume = 0.5f;
    config.loop = true;
    config.shuffle = false;
    config.map_soundtrack = false;
    nfsu2::musicModStart(config);
    if (!waitForAdded(1)) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 6;
    }
    const nfsu2::MusicPlayerStatus unmappedStatus = nfsu2::musicModStatus();
    if (!unmappedStatus.active || unmappedStatus.mapped || unmappedStatus.random ||
        unmappedStatus.context != -1 || !unmappedStatus.playing) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 54;
    }
    std::shared_ptr<PcmVoice> firstVoice;
    {
        std::lock_guard<std::mutex> lock(g_audioMutex);
        firstVoice = g_added[0];
    }
    if (!firstVoice || firstVoice->channels != 2 || firstVoice->bits != 16 ||
        firstVoice->rate != 44100 || firstVoice->samples.size() != 800 * 4 ||
        firstVoice->loop.load() || !firstVoice->playing.load() ||
        std::abs(firstVoice->left.load() - 0.5f) > 0.001f ||
        std::abs(firstVoice->right.load() - 0.5f) > 0.001f ||
        pcmSample(firstVoice, 0) != 12345 || pcmSample(firstVoice, 1) != 12345) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 7;
    }

    firstVoice->playing.store(false);
    if (!waitForAdded(2)) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 8;
    }
    std::shared_ptr<PcmVoice> secondVoice;
    bool removedFirst = false;
    {
        std::lock_guard<std::mutex> lock(g_audioMutex);
        secondVoice = g_added[1];
        removedFirst = g_removed.size() == 1 && g_removed[0] == firstVoice;
    }
    if (!removedFirst || !secondVoice || secondVoice->rate != 22050 ||
        secondVoice->samples.size() != 600 * 4 || pcmSample(secondVoice, 0) != -2345 ||
        pcmSample(secondVoice, 1) != 6789) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 10;
    }

    secondVoice->playing.store(false);
    if (!waitForAdded(3)) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 11;
    }
    std::shared_ptr<PcmVoice> looped;
    bool removedSecond = false;
    {
        std::lock_guard<std::mutex> lock(g_audioMutex);
        looped = g_added[2];
        removedSecond = g_removed.size() == 2 && g_removed[1] == secondVoice;
    }
    if (!removedSecond || !looped || looped->rate != 44100 ||
        looped->samples.size() != 800 * 4) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 13;
    }

    nfsu2::musicModShutdown();
    {
        std::lock_guard<std::mutex> lock(g_audioMutex);
        if (g_removed.size() != 3 || g_removed[2] != looped) {
            std::filesystem::remove_all(root, ec);
            return 14;
        }
    }
    const size_t addedAfterShutdown = g_added.size();
    nfsu2::musicModTick();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    if (g_added.size() != addedAfterShutdown) {
        std::filesystem::remove_all(root, ec);
        return 15;
    }

    config.loop = false;
    nfsu2::musicModStart(config);
    if (!waitForAdded(4)) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 16;
    }
    nfsu2::musicModShutdown();

    const auto mappedDir = root / "mapped";
    std::filesystem::create_directories(mappedDir, ec);
    if (ec) {
        std::filesystem::remove_all(root, ec);
        return 17;
    }
    std::vector<int32_t> feAudio(300, 555);
    std::vector<int32_t> igAudio;
    igAudio.reserve(400 * 2);
    for (uint32_t i = 0; i < 400; ++i) {
        igAudio.push_back(777);
        igAudio.push_back(-888);
    }
    const std::filesystem::path fePath = mappedDir / "generic-title.flac";
    const std::filesystem::path igPath = mappedDir / "Fluke - Switch Twitch.flac";
    if (!writeFlac(fePath, 1, 44100, feAudio, "LAX", "Xzibit") ||
        !writeFlac(igPath, 2, 22050, igAudio)) {
        std::filesystem::remove_all(root, ec);
        return 18;
    }

    nfsu2::FlacMetadata tags;
    std::string tagError;
    if (!nfsu2::readFlacMetadata(fePath.string(), tags, tagError) || tags.title != "LAX" ||
        tags.artist != "Xzibit" || tags.sample_rate != 44100 || tags.channels != 1) {
        std::filesystem::remove_all(root, ec);
        return 19;
    }
    const auto& catalog = nfsu2::soundtrackTracks();
    if (catalog.size() != 27) {
        std::filesystem::remove_all(root, ec);
        return 27;
    }
    for (const auto& entry : catalog) {
        nfsu2::FlacMetadata entryMeta;
        entryMeta.title = entry.title;
        entryMeta.artist = entry.artist;
        entryMeta.album = entry.album;
        const auto* byTags = nfsu2::matchSoundtrackTrack(entryMeta, "track.flac");
        const std::string filename = std::string(entry.artist) + " - " + entry.title + ".flac";
        const auto* byName = nfsu2::matchSoundtrackTrack({}, filename);
        if (!byTags || byTags->index != entry.index || !byName ||
            byName->index != entry.index) {
            std::filesystem::remove_all(root, ec);
            return 27;
        }
    }
    nfsu2::FlacMetadata meta;
    meta.title = "Riders on the Storm (Fredwreck Remix)";
    meta.artist = "Snoop Dogg feat. The Doors";
    const auto* track = nfsu2::matchSoundtrackTrack(meta, "unknown.flac");
    if (!track || track->index != 0 ||
        track->category != nfsu2::SoundtrackCategory::Frontend ||
        !nfsu2::matchSoundtrackTrack({}, "Chingy - I Do.flac") ||
        nfsu2::matchSoundtrackTrack({}, "Chingy - I Do.flac")->index != 2 ||
        !nfsu2::matchSoundtrackTrack({}, "Xzibit - LAX.flac") ||
        nfsu2::matchSoundtrackTrack({}, "Xzibit - LAX.flac")->index != 4 ||
        !nfsu2::matchSoundtrackTrack({}, "Ministry - No W.flac") ||
        nfsu2::matchSoundtrackTrack({}, "Ministry - No W.flac")->index != 17 ||
        nfsu2::matchSoundtrackTrack({}, "unrelated custom song.flac") != nullptr) {
        std::filesystem::remove_all(root, ec);
        return 20;
    }

    const size_t baseAdded = g_added.size();
    config.directory = mappedDir.string();
    config.volume = 0.4f;
    config.loop = true;
    config.shuffle = false;
    config.map_soundtrack = true;
    nfsu2::musicModStart(config);
    if (!waitForAdded(baseAdded + 1)) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 21;
    }
    std::shared_ptr<PcmVoice> feVoice;
    {
        std::lock_guard<std::mutex> lock(g_audioMutex);
        feVoice = g_added[baseAdded];
    }
    if (!feVoice || feVoice->rate != 44100 || feVoice->samples.size() != 300 * 4 ||
        std::abs(feVoice->left.load() - 0.4f) > 0.001f) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 22;
    }

    nfsu2::musicModTick(6u); // gameplay -> IG playlist
    if (!waitForAdded(baseAdded + 2)) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 23;
    }
    std::shared_ptr<PcmVoice> igVoice;
    bool removedFe = false;
    {
        std::lock_guard<std::mutex> lock(g_audioMutex);
        igVoice = g_added[baseAdded + 1];
        removedFe = !g_removed.empty() && g_removed.back() == feVoice;
    }
    const nfsu2::MusicPlayerStatus igStatus = nfsu2::musicModStatus();
    if (!igStatus.active || !igStatus.mapped || igStatus.random || igStatus.context != 1 ||
        !igStatus.playing) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 55;
    }
    if (!removedFe || !igVoice || igVoice->rate != 22050 ||
        igVoice->samples.size() != 400 * 4 || pcmSample(igVoice, 0) != 777 ||
        pcmSample(igVoice, 1) != -888) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 24;
    }

    nfsu2::musicModTick(3u); // frontend -> FE playlist
    if (!waitForAdded(baseAdded + 3)) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 25;
    }
    std::shared_ptr<PcmVoice> feVoiceAgain;
    bool removedIg = false;
    {
        std::lock_guard<std::mutex> lock(g_audioMutex);
        feVoiceAgain = g_added[baseAdded + 2];
        removedIg = !g_removed.empty() && g_removed.back() == igVoice;
    }
    const nfsu2::MusicPlayerStatus feStatus = nfsu2::musicModStatus();
    if (!feStatus.active || !feStatus.mapped || feStatus.context != 0 || !feStatus.playing) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 56;
    }
    if (!removedIg || !feVoiceAgain || feVoiceAgain->rate != 44100 ||
        feVoiceAgain->samples.size() != 300 * 4) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 26;
    }
    nfsu2::musicModShutdown();

#ifdef NFS_HAVE_MPG123
    if (const char* gameRoot = std::getenv("NFSU2_TEST_GAME_ROOT");
        gameRoot != nullptr && *gameRoot != '\0') {
        nfsu2::DecodedAudio original;
        std::string originalError;
        if (!nfsu2::decodeOriginalSoundtrack(gameRoot, 1, original, originalError) ||
            original.frames < 32000 || original.sample_rate != 32000 ||
            original.pcm.empty()) {
            std::filesystem::remove_all(root, ec);
            return 28;
        }
        const auto fallbackDir = root / "fallback";
        std::filesystem::create_directories(fallbackDir, ec);
        if (ec || !writeFlac(fallbackDir / "LAX.flac", 1, 44100, feAudio, "LAX", "Xzibit")) {
            std::filesystem::remove_all(root, ec);
            return 34;
        }
        const size_t baseFallback = g_added.size();
        config.directory = fallbackDir.string();
        config.game_root = gameRoot;
        config.volume = 0.5f;
        config.loop = true;
        config.shuffle = false;
        config.map_soundtrack = true;
        config.fallback_original = true;
        config.random = false;
        nfsu2::musicModStart(config);
        if (!waitForAdded(baseFallback + 1, 15000)) {
            nfsu2::musicModShutdown();
            std::filesystem::remove_all(root, ec);
            return 35;
        }
        std::shared_ptr<PcmVoice> fallbackVoice;
        {
            std::lock_guard<std::mutex> lock(g_audioMutex);
            fallbackVoice = g_added[baseFallback];
        }
        if (!fallbackVoice || fallbackVoice->rate != 32000 ||
            fallbackVoice->samples.size() < 100000 * 4u) {
            nfsu2::musicModShutdown();
            std::filesystem::remove_all(root, ec);
            return 36;
        }
        nfsu2::musicModShutdown();
    }
#endif

    const auto randomDir = root / "random";
    std::filesystem::create_directories(randomDir, ec);
    std::vector<int32_t> randomA(200, 1111);
    std::vector<int32_t> randomB;
    randomB.reserve(250 * 2);
    for (uint32_t i = 0; i < 250; ++i) {
        randomB.push_back(2222);
        randomB.push_back(-3333);
    }
    if (ec || !writeFlac(randomDir / "first.flac", 1, 44100, randomA) ||
        !writeFlac(randomDir / "second.flac", 2, 22050, randomB)) {
        std::filesystem::remove_all(root, ec);
        return 29;
    }
    const size_t baseRandom = g_added.size();
    config.directory = randomDir.string();
    config.game_root.clear();
    config.volume = 0.5f;
    config.loop = true;
    config.shuffle = false;
    config.map_soundtrack = false;
    config.fallback_original = false;
    config.random = true;
    nfsu2::musicModStart(config);
    if (!waitForAdded(baseRandom + 1)) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 30;
    }
    std::shared_ptr<PcmVoice> randomFirst;
    {
        std::lock_guard<std::mutex> lock(g_audioMutex);
        randomFirst = g_added[baseRandom];
    }
    if (!randomFirst) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 31;
    }
    randomFirst->playing.store(false);
    if (!waitForAdded(baseRandom + 2)) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 32;
    }
    std::shared_ptr<PcmVoice> randomSecond;
    {
        std::lock_guard<std::mutex> lock(g_audioMutex);
        randomSecond = g_added[baseRandom + 1];
    }
    if (!randomSecond || randomFirst->rate == randomSecond->rate ||
        !((randomFirst->rate == 44100 && randomSecond->rate == 22050) ||
          (randomFirst->rate == 22050 && randomSecond->rate == 44100))) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 33;
    }
    nfsu2::musicModShutdown();

    // Native EA Trax path: FLAC PCM goes through the game's stream reader for
    // mapped tracks; missing tracks keep the original output or silence.
    if (nfs_ea_trax_start(mappedDir.string().c_str(), 1) != 1 ||
        !nfs_ea_trax_active()) {
        std::filesystem::remove_all(root, ec);
        return 40;
    }
    nfs_ea_trax_status eaStatus{};
    nfs_ea_trax_get_status(&eaStatus);
    if (!eaStatus.active || eaStatus.fallback_original != 1 || eaStatus.original_muted != 0 ||
        eaStatus.current_track != -1 || eaStatus.has_flac != 0 || eaStatus.decode_state != 0 ||
        eaStatus.mapped_tracks != 2) {
        nfs_ea_trax_shutdown();
        std::filesystem::remove_all(root, ec);
        return 57;
    }
    nfs_ea_trax_on_song_start(4u); // LAX (FE), mono 44100 Hz sample 555
    float nativeSample = 0.0f;
    bool ready = false;
    const auto nativeDeadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(5000);
    while (std::chrono::steady_clock::now() < nativeDeadline) {
        nativeSample = 0.0f;
        if (nfs_ea_trax_fill_side(0, 1u, &nativeSample, 44100u, 0, 1.0f) &&
            nativeSample != 0.0f) {
            ready = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (!ready || std::abs(nativeSample - 555.0f) > 0.01f) {
        nfs_ea_trax_shutdown();
        std::filesystem::remove_all(root, ec);
        return 41;
    }
    nfs_ea_trax_get_status(&eaStatus);
    if (!eaStatus.active || eaStatus.current_track != 4 || eaStatus.has_flac != 1 ||
        eaStatus.decode_state != 2 || eaStatus.mapped_tracks != 2) {
        nfs_ea_trax_shutdown();
        std::filesystem::remove_all(root, ec);
        return 58;
    }
    float rightSample = 0.0f;
    if (!nfs_ea_trax_fill_side(1, 1u, &rightSample, 44100u, 0, 1.0f) ||
        std::abs(rightSample - 555.0f) > 0.01f) {
        nfs_ea_trax_shutdown();
        std::filesystem::remove_all(root, ec);
        return 42;
    }

    // IG track: stereo channels stay separated, volume scale and pause keep
    // the read position.
    nfs_ea_trax_on_song_start(6u); // Switch/Twitch, stereo 22050 Hz
    float left = 0.0f;
    ready = false;
    const auto nativeDeadline2 =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(5000);
    while (std::chrono::steady_clock::now() < nativeDeadline2) {
        left = 0.0f;
        if (nfs_ea_trax_fill_side(0, 1u, &left, 44100u, 0, 1.0f) && left != 0.0f) {
            ready = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (!ready || std::abs(left - 777.0f) > 0.01f) {
        nfs_ea_trax_shutdown();
        std::filesystem::remove_all(root, ec);
        return 43;
    }
    rightSample = 0.0f;
    if (!nfs_ea_trax_fill_side(1, 1u, &rightSample, 44100u, 0, 1.0f) ||
        std::abs(rightSample - (-888.0f)) > 0.01f) {
        nfs_ea_trax_shutdown();
        std::filesystem::remove_all(root, ec);
        return 44;
    }
    float pausedSample = 1.0f;
    if (!nfs_ea_trax_fill_side(0, 16u, &pausedSample, 44100u, 1, 1.0f) ||
        pausedSample != 0.0f) {
        nfs_ea_trax_shutdown();
        std::filesystem::remove_all(root, ec);
        return 45;
    }
    // Missing catalog track with fallback_original=1: leave original output.
    nfs_ea_trax_on_song_start(0u); // Riders on the Storm (no FLAC here)
    nfs_ea_trax_get_status(&eaStatus);
    if (!eaStatus.active || eaStatus.current_track != 0 || eaStatus.has_flac != 0 ||
        eaStatus.decode_state != 0) {
        nfs_ea_trax_shutdown();
        std::filesystem::remove_all(root, ec);
        return 59;
    }
    float untouched = 123.0f;
    if (nfs_ea_trax_fill_side(0, 1u, &untouched, 44100u, 0, 1.0f) != 0 ||
        untouched != 123.0f) {
        nfs_ea_trax_shutdown();
        std::filesystem::remove_all(root, ec);
        return 46;
    }
    // Stopping the song leaves the game's original audio alone.
    nfs_ea_trax_on_song_start(4u);
    nfs_ea_trax_on_song_stop();
    untouched = 321.0f;
    if (nfs_ea_trax_fill_side(0, 1u, &untouched, 44100u, 0, 1.0f) != 0 ||
        untouched != 321.0f) {
        nfs_ea_trax_shutdown();
        std::filesystem::remove_all(root, ec);
        return 47;
    }
    nfs_ea_trax_shutdown();
    nfs_ea_trax_get_status(&eaStatus);
    if (nfs_ea_trax_active() || eaStatus.active || eaStatus.current_track != -1 ||
        eaStatus.mapped_tracks != 0) {
        std::filesystem::remove_all(root, ec);
        return 48;
    }
    // fallback_original=0: missing catalog tracks are silent.
    if (nfs_ea_trax_start(mappedDir.string().c_str(), 0) != 1) {
        std::filesystem::remove_all(root, ec);
        return 49;
    }
    nfs_ea_trax_get_status(&eaStatus);
    if (!eaStatus.active || eaStatus.fallback_original != 0 || eaStatus.mapped_tracks != 2) {
        nfs_ea_trax_shutdown();
        std::filesystem::remove_all(root, ec);
        return 60;
    }
    nfs_ea_trax_on_song_start(0u);
    float silent = 55.0f;
    if (nfs_ea_trax_fill_side(0, 1u, &silent, 44100u, 0, 1.0f) != 1 ||
        silent != 0.0f) {
        nfs_ea_trax_shutdown();
        std::filesystem::remove_all(root, ec);
        return 50;
    }
    nfs_ea_trax_shutdown();

    std::filesystem::remove_all(root, ec);
    return 0;
}
