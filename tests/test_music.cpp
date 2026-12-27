// SPDX-License-Identifier: MIT
// Standalone tests for the FLAC decoder and custom-music playlist mod.
#include "audio_bus.h"
#include "flac_decoder.h"
#include "music_player.h"

#include <FLAC/stream_encoder.h>

#include <chrono>
#include <cmath>
#include <cstdint>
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
               const std::vector<int32_t>& interleaved) {
    const uint32_t frames = static_cast<uint32_t>(interleaved.size() / channels);
    FLAC__StreamEncoder* encoder = FLAC__stream_encoder_new();
    if (!encoder)
        return false;
    FLAC__stream_encoder_set_channels(encoder, channels);
    FLAC__stream_encoder_set_bits_per_sample(encoder, 16);
    FLAC__stream_encoder_set_sample_rate(encoder, sampleRate);
    FLAC__stream_encoder_set_total_samples_estimate(encoder, frames);
    const FLAC__StreamEncoderInitStatus init =
        FLAC__stream_encoder_init_file(encoder, path.c_str(), nullptr, nullptr);
    if (init != FLAC__STREAM_ENCODER_INIT_STATUS_OK) {
        FLAC__stream_encoder_delete(encoder);
        return false;
    }
    const FLAC__bool ok =
        FLAC__stream_encoder_process_interleaved(encoder, interleaved.data(), frames);
    const FLAC__bool finish = FLAC__stream_encoder_finish(encoder);
    FLAC__stream_encoder_delete(encoder);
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
    nfsu2::musicModStart(config);
    if (!waitForAdded(1)) {
        nfsu2::musicModShutdown();
        std::filesystem::remove_all(root, ec);
        return 6;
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
    std::filesystem::remove_all(root, ec);
    return 0;
}
