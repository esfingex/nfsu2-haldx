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
- `guest_profile.{h,cpp}`: NFSU2 `GameProfile` setup consumed by generic
  haldx HLE (`haldx::runtime::game_profile.h`); paths/aliases/disc switch,
  regional probes, movie trace, registry clamps/persistence and worker thread
  tuning live here.
- `guest_win32_{compat,window,core,gdi,tapi,comm}.inc`, `guest_threads.inc`,
  `guest_audio.inc`, `guest_files.inc`, `guest_charset.inc`,
  `guest_format.inc`, `guest_resources.inc` and `guest_dinput_feedback.inc`
  moved to `../haldx/include/haldx/runtime/hle/`; the cartridge includes them
  textually after global haldx headers. `audio_watchdog.h` and
  `performance_tuner.h` are wrappers to `../haldx/include/haldx/port/` with
  compatibility alias namespaces for the platform fragments.
- `guest_registry.inc`: HLE de registro específico de NFSU2 (claves, defaults
  y persistencia), separado de `guest_kernel.inc` genérico.

The lifted C itself lives in `../gen/` (gitignored). `runtime/` keeps the
guest runtime/PE bootstrap, NFSU2 `GameProfile`, registry policy and the
game-specific FEng/input/network/extra-options/widescreen hooks; generic
HLE and platform mechanisms live in `../haldx`.
