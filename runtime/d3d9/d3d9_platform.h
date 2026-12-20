// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <d3d9.h>
void* resolveGraphicsCacheSymbol(const char* name);
struct ANativeWindow;

void nfsu2D3D9PlatformBeforeRendererInit();
void nfsu2D3D9PlatformConfigureBackend();
void nfsu2D3D9PlatformSetHostWindow(ANativeWindow* window, bool nativeGles, bool nativeVk);
D3DMULTISAMPLE_TYPE nfsu2D3D9PlatformMultiSampleType(uint32_t type);
DWORD nfsu2D3D9PlatformMultiSampleQuality(uint32_t quality);
BOOL nfsu2D3D9PlatformWindowed();
uint32_t nfsu2D3D9PlatformRefreshRate(uint32_t requested);
void nfsu2D3D9PlatformShutdown();
void nfsu2D3D9PlatformDeviceActive(IDirect3DDevice9* device);
void nfsu2D3D9PlatformContrastPreFrame(void* guestBase);
void nfsu2D3D9PlatformContrastPostFrame(void* guestBase);
