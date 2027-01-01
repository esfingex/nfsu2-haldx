// SPDX-License-Identifier: MIT
// Compact music/theme/FLAC state appended to perf and guest_prof telemetry.
#pragma once

#include "ea_trax_music.h"
#include "music_player.h"

#include <cstddef>
#include <cstdio>

namespace nfsu2 {

inline void formatMusicTelemetry(const nfs_ea_trax_status& ea,
                                 const MusicPlayerStatus& player, char* out, size_t size) {
    if (out == nullptr || size == 0)
        return;
    if (ea.active) {
        static const char* const states[] = {"none", "decoding", "ready", "failed"};
        const int state = ea.decode_state >= 0 && ea.decode_state <= 3 ? ea.decode_state : 0;
        std::snprintf(out, size, "music=ea trk=%d flc=%d st=%s fb=%d muted=%d map=%u",
                      ea.current_track, ea.has_flac ? 1 : 0, states[state],
                      ea.fallback_original ? 1 : 0, ea.original_muted ? 1 : 0, ea.mapped_tracks);
        return;
    }
    if (player.active) {
        const char* context = player.context == 0 ? "FE" : (player.context == 1 ? "IG" : "-");
        std::snprintf(out, size, "music=player trk=- flc=%d st=- ctx=%s play=%d ready=%u muted=%d",
                      player.mapped ? 1 : 0, context, player.playing ? 1 : 0, player.ready,
                      ea.original_muted ? 1 : 0);
        return;
    }
    std::snprintf(out, size, "music=game trk=- flc=0 st=- fb=%d muted=%d",
                  ea.fallback_original ? 1 : 0, ea.original_muted ? 1 : 0);
}

} // namespace nfsu2
