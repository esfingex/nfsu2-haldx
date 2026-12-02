// SPDX-License-Identifier: MIT
// Headless stand-ins for the widescreen/HUD geometry. The Android and Windows
// hosts link the real src/runtime/widescreen.c; the portable runtime check
// only needs the symbols so the guest can boot without a display.
#include "nfs_widescreen.h"

void nfs_widescreen_init(const char* /*game_root*/) {}

void nfs_widescreen_set_screen_mode(int /*mode*/) {}

void nfs_widescreen_set_resolution(unsigned /*width*/, unsigned /*height*/) {}

int nfs_widescreen_hud_entries(void) { return 0; }

void nfs_widescreen_set_minimap_offset(float /*dy*/) {}

void nfs_widescreen_set_bank_left(int /*enabled*/) {}

void nfs_widescreen_set_sms_nav_offset(float /*dy*/) {}

void nfs_widescreen_set_hud_safe_area(int /*enabled*/) {}

void nfs_widescreen_set_draw_distance(float /*distance*/) {}

void nfs_widescreen_set_forward_culling(int /*enabled*/) {}

int nfs_widescreen_get_forward_culling(void) { return 0; }

void nfs_widescreen_set_frame_rate(unsigned /*fps*/) {}

void nfs_widescreen_apply_frame_rate(void) {}
