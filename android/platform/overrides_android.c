// SPDX-License-Identifier: MIT
// Android-only guest overrides.
#include <dlfcn.h>
#include <stdint.h>
#include "recomp_types.h"
#include "nfs_runtime.h"

/* 0x005C68D0: Bleach Bypass post-processing pass.
 * Original PC code executes a 3-pass ping-pong render target pipeline across
 * full-screen surfaces and calls CPU LockRect, saturating memory bandwidth on
 * mobile TBDR GPUs and dropping framerate from 60 to 40-45 FPS (Issue #70).
 * Replaced on Android with zero-bandwidth hardware tone regulation
 * (SetGammaRamp S-curve), maintaining the Enhanced Contrast aesthetic with
 * solid 60 FPS. Desktop runs the original lifted body instead. */
static void ov_bleach_bypass(void) {
    static void (*s_contrast_tone)(int) = NULL;
    if (!s_contrast_tone) {
        void *h = dlopen("libgame_core.so", RTLD_NOLOAD);
        if (!h) h = dlopen("libgame_core.so", RTLD_NOW | RTLD_GLOBAL);
        if (!h) h = dlopen("libgraphics_cache.so", RTLD_NOW | RTLD_LOCAL);
        s_contrast_tone = h ? (void (*)(int))dlsym(h, "nfs_contrast_regulator_post_frame") : NULL;
        if (!s_contrast_tone) s_contrast_tone = h ? (void (*)(int))dlsym(h, "nfs_contrast_apply_hardware_tone") : NULL;
        if (!s_contrast_tone) s_contrast_tone = (void (*)(int))dlsym(RTLD_DEFAULT, "nfs_contrast_apply_hardware_tone");
    }
    if (s_contrast_tone) s_contrast_tone(1);
    if (MEM32(0x008708F4u) != 0xFFFFFFFFu) {
        MEM32(0x008708F4u) = 0xFFFFFFFFu;
    }
    g_esp += 4;
}

static const struct { uint32_t va; nfs_override_fn fn; } k_platform_overrides[] = {
    { 0x005C68D0u, ov_bleach_bypass },
};

nfs_override_fn nfs_platform_override_lookup(uint32_t va) {
    for (unsigned i = 0; i < sizeof k_platform_overrides / sizeof k_platform_overrides[0]; i++)
        if (k_platform_overrides[i].va == va) return k_platform_overrides[i].fn;
    return 0;
}

int nfs_platform_override_count(void) {
    return (int)(sizeof k_platform_overrides / sizeof k_platform_overrides[0]);
}
