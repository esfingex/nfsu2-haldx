// SPDX-License-Identifier: MIT
// Decodes the original NFSU2 music tracks from the user's SDATA/sdat.viv.
// The archive and audio are never copied into the repository; they are read
// at runtime from the user's own game installation.
#pragma once

#include <string>

#include "flac_decoder.h"

namespace nfsu2 {

// track_index is the EA Trax index 0..26 in the SPEED2.EXE catalog.
bool decodeOriginalSoundtrack(const std::string& game_root, int track_index, DecodedAudio& output,
                              std::string& error);

} // namespace nfsu2
