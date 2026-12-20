// SPDX-License-Identifier: MIT
// Android D3D9 platform hooks: ANativeWindow frame rate, hardware contrast
// gamma ramp, DXVK tuner environment and mobile MSAA clamp.
#include "d3d9_platform.h"
#include "d3d9_bridge.h"
#include <android/native_window.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>

static IDirect3DDevice9* s_active_d3d9_device = nullptr;

extern "C" void nfs_d3d9_set_enhanced_contrast_ramp(int enable) {
    if (!s_active_d3d9_device) return;
    D3DGAMMARAMP ramp;
    if (enable) {
        static auto s_lr_ramp_fn = reinterpret_cast<int(*)(uint16_t*)>(resolveGraphicsCacheSymbol("nfs_lightroom_get_ramp"));
        if (s_lr_ramp_fn && s_lr_ramp_fn(reinterpret_cast<uint16_t*>(ramp.red)) == 0) {
            std::memcpy(ramp.green, ramp.red, sizeof(ramp.red));
            std::memcpy(ramp.blue, ramp.red, sizeof(ramp.red));
        } else {
            // Lightroom photographic tone reproduction:
            // EV+0.01, Contrast+15, Highlight-35, Shadow-12, White+16, Black+22, Dehaze+20
            for (int i = 0; i < 256; i++) {
                float c = i / 255.0f;
                c = std::clamp(c * 1.00695555f, 0.0f, 1.0f);
                float s_curve = c * c * (3.0f - 2.0f * c);
                c = c * 0.85f + s_curve * 0.15f;
                float th = std::clamp((c - 0.5f) / 0.5f, 0.0f, 1.0f);
                c += -0.35f * 0.20f * (th * th * (3.0f - 2.0f * th)) * (c - 0.5f);
                float tw = std::clamp((c - 0.75f) / 0.25f, 0.0f, 1.0f);
                c += 0.16f * 0.15f * (tw * tw * (3.0f - 2.0f * tw)) * (1.0f - c);
                float ts = std::clamp((0.5f - c) / 0.5f, 0.0f, 1.0f);
                c += -0.12f * 0.18f * (ts * ts * (3.0f - 2.0f * ts)) * (0.5f - c);
                float tb = std::clamp((0.25f - c) / 0.25f, 0.0f, 1.0f);
                c += 0.22f * 0.10f * (tb * tb * (3.0f - 2.0f * tb)) * c;
                c -= 0.20f * 0.12f * (1.0f - c) * c;
                WORD w = static_cast<WORD>(std::clamp(c, 0.0f, 1.0f) * 65535.0f);
                ramp.red[i] = w;
                ramp.green[i] = w;
                ramp.blue[i] = w;
            }
        }
    } else {
        for (int i = 0; i < 256; i++) {
            WORD w = static_cast<WORD>(i * 257);
            ramp.red[i] = w;
            ramp.green[i] = w;
            ramp.blue[i] = w;
        }
    }
    s_active_d3d9_device->SetGammaRamp(0, D3DSGR_NO_CALIBRATION, &ramp);
}


void nfsu2D3D9PlatformBeforeRendererInit() {
    auto reg_fn = reinterpret_cast<void(*)(void(*)(int))>(
        resolveGraphicsCacheSymbol("nfs_contrast_regulator_register_callback"));
    if (!reg_fn) reg_fn = reinterpret_cast<void(*)(void(*)(int))>(
        resolveGraphicsCacheSymbol("nfs_contrast_register_ramp_callback"));
    if (reg_fn) reg_fn(nfs_d3d9_set_enhanced_contrast_ramp);
    static auto s_tuner_env = reinterpret_cast<int(*)()>(
        dlsym(RTLD_DEFAULT, "nfs_dxvk_tuner_apply_environment"));
    if (s_tuner_env) s_tuner_env();
    if (std::getenv("NFSU2_NO_CULL")) {
        static auto s_cull_enable = reinterpret_cast<void(*)(int)>(
            resolveGraphicsCacheSymbol("nfs_camera_cull_set_enabled"));
        if (s_cull_enable) s_cull_enable(0);
    }
}

void nfsu2D3D9PlatformConfigureBackend() {
    // android_main provides a writable private cache before creating DXVK.
    if (!std::getenv("DXVK_STATE_CACHE_PATH")) setenv("DXVK_STATE_CACHE", "0", 1);
    setenv("DXVK_LOG_PATH", "none", 1);
}

void nfsu2D3D9PlatformSetHostWindow(ANativeWindow* window, bool nativeGles, bool nativeVk) {
    if (window) {
        typedef int32_t (*PFN_ANativeWindow_setFrameRateWithChangeFrameRateStrategy)(
            ANativeWindow*, float, int8_t, int8_t);
        typedef int32_t (*PFN_ANativeWindow_setFrameRate)(ANativeWindow*, float, int8_t);
        static auto pfnStrategy = reinterpret_cast<PFN_ANativeWindow_setFrameRateWithChangeFrameRateStrategy>(
            dlsym(RTLD_DEFAULT, "ANativeWindow_setFrameRateWithChangeFrameRateStrategy"));
        static auto pfnSetFrameRate = reinterpret_cast<PFN_ANativeWindow_setFrameRate>(
            dlsym(RTLD_DEFAULT, "ANativeWindow_setFrameRate"));
        if (pfnStrategy) {
            pfnStrategy(window, 60.0f, 0, 1);
        } else if (pfnSetFrameRate) {
            pfnSetFrameRate(window, 60.0f, 0);
        }
    }
    if (nativeGles) {
        static auto s_native_window = reinterpret_cast<int(*)(void*)>(
            resolveGraphicsCacheSymbol("nfs_native_gles_set_window"));
        if (s_native_window) s_native_window(window);
    } else if (nativeVk) {
        static auto s_native_vk_window = reinterpret_cast<int(*)(void*)>(
            resolveGraphicsCacheSymbol("nfs_native_vk_set_window"));
        if (s_native_vk_window) s_native_vk_window(window);
    }
}

D3DMULTISAMPLE_TYPE nfsu2D3D9PlatformMultiSampleType(uint32_t /*type*/) {
    // Mobile GPUs: clamp MSAA to NONE to eliminate broken tile-based resolves.
    return D3DMULTISAMPLE_NONE;
}
DWORD nfsu2D3D9PlatformMultiSampleQuality(uint32_t /*quality*/) { return 0; }
BOOL nfsu2D3D9PlatformWindowed() { return FALSE; }
uint32_t nfsu2D3D9PlatformRefreshRate(uint32_t requested) { return requested; }
void nfsu2D3D9PlatformShutdown() {}
void nfsu2D3D9PlatformDeviceActive(IDirect3DDevice9* device) {
    s_active_d3d9_device = device;
}
void nfsu2D3D9PlatformContrastPreFrame(void* guestBase) {
    static int(*s_contrast_pre)(void*) = nullptr;
    if (!s_contrast_pre) s_contrast_pre = reinterpret_cast<int(*)(void*)>(
        resolveGraphicsCacheSymbol("nfs_contrast_regulator_pre_frame"));
    if (s_contrast_pre) s_contrast_pre(guestBase);
}
void nfsu2D3D9PlatformContrastPostFrame(void* guestBase) {
    static int(*s_contrast_post)(void*) = nullptr;
    if (!s_contrast_post) s_contrast_post = reinterpret_cast<int(*)(void*)>(
        resolveGraphicsCacheSymbol("nfs_contrast_regulator_post_frame"));
    if (s_contrast_post) s_contrast_post(guestBase);
    else {
        static uint32_t(*s_contrast_sync)(void*) = nullptr;
        if (!s_contrast_sync) s_contrast_sync = reinterpret_cast<uint32_t(*)(void*)>(
            resolveGraphicsCacheSymbol("nfs_contrast_sync_ingame"));
        if (s_contrast_sync) s_contrast_sync(guestBase);
    }
}
