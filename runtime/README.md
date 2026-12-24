# Runtime

Portable guest runtime and Win32 HLE imported from the NFSU2 Revived
reference implementation (MIT) and adapted to build headless on Linux.

- `guest_runtime.cpp` owns the guest memory, PE load, dispatch, HLE and the
  NFSU2 boot sequence.
- `*.inc` are the HLE modules included into that translation unit.
- Platform sources are selected from `../linux/` (active) or `../android/`
  (isolated); `runtime/` itself contains no platform-specific branches.
- `linux/compat/android/log.h` is the non-Android `<android/log.h>` shim.
- `input_mapping.{h,cpp}` is the shared input-remap model; platform UIs live
  under `linux/input_mapper/` and (future) `android/input_mapper/`.
- `guest_memory.h`, `guest_heap.h`, `frame_pacer.h`, `runtime_log.h`,
  `guest_bridge_arena.h`, `thunk_code_guard.h` and `audio_resampler.h` are
  compatibility wrappers to `../haldx/include/haldx/`.
- `guest_win32_{compat,window,core,gdi,tapi,comm}.inc`,
  `guest_threads.inc` and `guest_audio.inc` moved to
  `../haldx/include/haldx/runtime/hle/`; the cartridge still includes them
  textually and supplies `guestTuneWorkerThread(bool)`. `audio_watchdog.h` is
  now a wrapper to `haldx/port/audio_watchdog.h` with a compatibility alias
  namespace for the platform fragments.

The lifted C itself lives in `../gen/` (gitignored). This directory is the
runtime source that will be split into a generic `haldx` runtime and an
NFSU2-specific profile in the HLE-separation milestone.
