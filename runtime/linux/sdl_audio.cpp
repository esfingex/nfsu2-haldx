// SPDX-License-Identifier: MIT
// SDL3 audio output for the Linux player.
//
// The Android runtime renders PcmMixer voices from an AAudio callback. On the
// desktop there is no AAudio, so the DirectSound HLE used to run without any
// physical output (only the synthetic clock advanced buffer positions). This
// file feeds the same PcmMixer from an SDL3 float stereo stream, which makes
// music and sound effects audible without touching the guest audio path.
#include <SDL3/SDL.h>

#include <atomic>
#include <cstdio>
#include <vector>

#include "audio_mixer.h"
#include "audio_watchdog.h"

namespace {

PcmMixer* mixer = nullptr;
SDL_AudioStream* stream = nullptr;
std::atomic<bool> running{false};

void SDLCALL renderAudio(void*, SDL_AudioStream* output, int additional, int) {
    if (!running.load(std::memory_order_relaxed) || additional <= 0) {
        return;
    }
    const int frames = additional / static_cast<int>(sizeof(float) * 2);
    if (frames <= 0) {
        return;
    }
    static thread_local std::vector<float> buffer;
    buffer.assign(static_cast<size_t>(frames) * 2, 0.0f);
    if (mixer != nullptr) {
        mixer->render(buffer.data(), static_cast<unsigned>(frames));
    }
    SDL_PutAudioStreamData(output, buffer.data(), additional);
    nfs_audio_watchdog::notifyCallbackRendered();
}

} // namespace

extern "C" bool nfsu2_linux_audio_start(PcmMixer* target) {
    if (target == nullptr) {
        return false;
    }
    if (stream != nullptr) {
        return true;
    }
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "nfsu2-player: SDL audio unavailable: %s\n", SDL_GetError());
        return false;
    }

    SDL_AudioSpec spec{};
    spec.format = SDL_AUDIO_F32;
    spec.channels = 2;
    spec.freq = 48000;

    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec,
                                       renderAudio, nullptr);
    if (stream == nullptr) {
        std::fprintf(stderr, "nfsu2-player: SDL_OpenAudioDeviceStream failed: %s\n",
                     SDL_GetError());
        return false;
    }

    SDL_AudioSpec obtained{};
    int obtainedFrames = 0;
    if (SDL_GetAudioStreamFormat(stream, &obtained, nullptr)) {
        if (obtained.freq > 0) {
            spec.freq = obtained.freq;
        }
        if (obtained.channels > 0) {
            spec.channels = obtained.channels;
        }
    }
    (void)obtainedFrames;

    mixer = target;
    mixer->rate = static_cast<unsigned>(spec.freq);
    running.store(true, std::memory_order_release);
    if (!SDL_ResumeAudioStreamDevice(stream)) {
        std::fprintf(stderr, "nfsu2-player: SDL_ResumeAudioStreamDevice failed: %s\n",
                     SDL_GetError());
        running.store(false, std::memory_order_release);
        SDL_DestroyAudioStream(stream);
        stream = nullptr;
        return false;
    }
    std::fprintf(stderr, "nfsu2-player: SDL audio %d Hz %d ch\n", spec.freq, spec.channels);
    return true;
}

extern "C" void nfsu2_linux_audio_stop() {
    running.store(false, std::memory_order_release);
    if (stream != nullptr) {
        SDL_PauseAudioStreamDevice(stream);
        SDL_DestroyAudioStream(stream);
        stream = nullptr;
    }
    mixer = nullptr;
}
