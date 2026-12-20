// SPDX-License-Identifier: MIT
// Adapter between the NFSU2 DirectSound HLE and haldx's generic SDL3 output.
#include <haldx/port/sdl_audio.h>

#include "audio_mixer.h"
#include "audio_watchdog.h"

extern "C" bool nfsu2_linux_audio_start(PcmMixer* mixer) {
    if (mixer == nullptr) {
        return false;
    }
    return haldx::port::startSdlAudio(*mixer,
                                      nfs_audio_watchdog::notifyCallbackRendered);
}

extern "C" void nfsu2_linux_audio_stop() {
    haldx::port::stopSdlAudio();
}
