# Android platform sources

These files are the Android-specific half of the port. They are kept isolated
from the Linux build and from the portable `runtime/` core:

- `platform/guest_*_platform.inc`: HLE fragments included by the shared
  `runtime/guest_*.inc` through the platform include directory.
- `platform/runtime_log_platform.h`: Android `__android_log_print` adapter.
- `platform/d3d9_platform.cpp`: Android D3D9 hooks (ANativeWindow frame rate,
  hardware contrast gamma ramp, DXVK Android tuner environment, mobile MSAA
  clamp to `NONE`).
- `platform/overrides_android.c`: Android-only guest override for `0x005C68D0`
  (Bleach Bypass gamma approximation used on TBDR mobile GPUs).
- `platform/platform_headers.h`: NDK-only system headers used by the fragments.

The current CMake build only wires `NFSU2_PLATFORM=linux`; when the Android port
is resumed it should select this directory instead of `linux/` and define
`NFS_D3D9_BACKEND` for the player target. Android UI for input mapping belongs
under `android/input_mapper/` and must reuse `runtime/input_mapping.{h,cpp}`.
