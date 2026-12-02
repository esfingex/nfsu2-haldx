// SPDX-License-Identifier: MIT
// The PCM mixer is generic and now lives in haldx::port. Keep the historical
// names used by the NFSU2 DirectSound HLE.
#pragma once

#include <haldx/port/audio_mixer.h>

using PcmVoice = haldx::port::PcmVoice;
using PcmMixer = haldx::port::PcmMixer;
