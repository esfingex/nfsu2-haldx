// SPDX-License-Identifier: MIT
// Native EA Trax music replacement: feeds mapped FLAC tracks into the game's
// own music stream reader, so EA Trax playlist/volume/pause and missing-track
// original fallback all stay controlled by the game.
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int nfs_ea_trax_start(const char* directory, int fallback_original, const char* game_root);
void nfs_ea_trax_shutdown(void);
void nfs_ea_trax_on_song_start(uint32_t index);
void nfs_ea_trax_on_song_stop(void);
// Returns 1 when the custom music subsystem handled the output buffer,
// 0 when the game's original reader output should be kept (missing track or
// fallback disabled/corrupt).
int nfs_ea_trax_fill_side(int side, uint32_t frames, float* out, uint32_t mixer_rate, int paused,
                          float scale);
int nfs_ea_trax_active(void);
int nfs_ea_trax_fallback_original(void);
void nfs_ea_trax_set_original_muted(int muted);
int nfs_ea_trax_original_muted(void);

#ifdef __cplusplus
}
#endif
