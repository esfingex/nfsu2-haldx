// SPDX-License-Identifier: MIT
// Built-in NFSU2 EA Trax catalog used to map local FLAC files to FE/IG slots.
#pragma once

#include <string>
#include <vector>

#include "flac_decoder.h"

namespace nfsu2 {

enum class SoundtrackCategory { Frontend, Ingame };

struct SoundtrackTrack {
    int index = -1;
    const char* title = "";
    const char* artist = "";
    const char* album = "";
    SoundtrackCategory category = SoundtrackCategory::Ingame;
};

const std::vector<SoundtrackTrack>& soundtrackTracks();

// Matches FLAC metadata (title/artist/album) and the filename stem against the
// 27-track NFSU2 catalog. Returns nullptr when the file is not recognized.
const SoundtrackTrack* matchSoundtrackTrack(const FlacMetadata& metadata,
                                            const std::string& path);

} // namespace nfsu2
