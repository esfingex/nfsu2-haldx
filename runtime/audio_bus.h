// SPDX-License-Identifier: MIT
// Host audio bus bridge: exposes the DirectSound mixer to cartridge mods.
#pragma once

#include <memory>

#include "audio_mixer.h"

namespace nfsu2 {

bool audioBusAddVoice(const std::shared_ptr<PcmVoice>& voice);
void audioBusRemoveVoice(const std::shared_ptr<PcmVoice>& voice);

} // namespace nfsu2
