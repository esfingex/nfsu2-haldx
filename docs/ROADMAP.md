# Roadmap

"Done" below means it runs in the Linux player (SDL3 + DXVK Native) and has a
verification gate or QA evidence; known gaps stay unchecked.

## v0.1 — Cartridge scaffold (done)

- [x] Cartridge shared library with the haldx C descriptor.
- [x] `NFSU2_GAME_ROOT` validation for `SPEED2.EXE`.
- [x] Lifted C and work artifacts moved into `gen/` and `work/` (gitignored).
- [x] `find_package(haldx)` build boundary.
- [x] Smoke check through `haldx-console` (`scripts/check.sh`).

## v0.2 — Vertical slice (done)

- [x] Compile `gen/` into the cartridge (`nfsu2_guest`).
- [x] Boot the guest entry point through the portable runtime
      (`connectGuestRuntime()`).
- [x] Registry and file HLE, with the Win32 modules the game imports.
- [x] D3D9 calls served by the generic D3D9 → DXVK Native bridge
      (`haldx::d3d9` in `../haldx`). The cartridge alone stays headless and
      stops at the D3D9 boundary; the interactive cartridge entry point runs
      the full SDL3+DXVK player through `haldx <path>`.
- [x] Interactive loop in the player: the guest runs on a worker thread while
      the SDL3 host loop runs on the main thread.
- [ ] Cartridge `init` still calls `connectGuestRuntime()` synchronously; the
      worker loop for the `haldx-console` path is pending.

## v0.2b — HLE separation

- [x] Already shared through `haldx::port`: config loader, PCM mixer, SDL3
      audio output, `keymap`/`padmap` remap parser and the AntiMicroX profile
      reader.
- [x] Generic lift driver + pcrecomp patches moved to `haldx`
      (`tools/lift/`, `patches/pcrecomp/`).
- [x] Generic D3D9 → DXVK bridge, DXVK window helper and Linux D3D9 platform
      hooks moved to `haldx::d3d9`.
- [x] Generic SDL3 host kit (window/event loop, remap, AntiMicroX profile,
      screenshots, scripted keys) moved to `haldx::sdl3_host`; DIK table in
      `haldx/port/dik.h`.
- [x] Shared runtime headers (`guest_memory`, `guest_heap`, `frame_pacer`,
      `runtime_log`, `audio_resampler`) owned by `haldx`; cartridge keeps
      compatibility wrappers.
- [x] Move generic Win32 HLE and runtime helpers to `haldx`
      (`haldx/runtime/hle/`, `haldx/runtime/`, `haldx/port/`).
- [x] Keep NFSU2 patches, widescreen and Extra Options in the cartridge.
- [x] Define the `GameProfile` boundary between console and cartridge
      (`runtime/guest_profile.cpp`).
- [ ] Move the remaining generic PE/dispatch bootstrap from the cartridge to
      `haldx` (optional, larger refactor).

## v0.3 — Graphics, audio, input

- [x] D3D9 → DXVK Native backend as generic `haldx::d3d9`; cartridge profile
      values (retained depth descriptor, env config) are injected locally.
- [x] Desktop audio: `PcmMixer` output through SDL3.
- [ ] AAudio backend (Android).
- [x] DirectInput delivery over the SDL3 host for driving and menus: keyboard
      scan → DIK table (`nfsu2.dik` test), buffered events and `.amgp`
      gamepad profiles.
- [ ] Android input path.
- [x] Front end rendered: title, menus and selection screens.

## v0.4 — Playable

- [x] Intro chain, menus, free roam and race run.
- [ ] Native pause/map/SMS (FEng) in free roam: the guest bridge shows the
      game's native pause options, world map and SMS mailbox with the menu
      action map and FEng listener. Native FEng close/submenu cleanup and
      help-bar native hide await manual QA, and submenu navigation/Escape
      parity remains open.
- [ ] Desktop visual parity: original Bleach Bypass/
      OverBright, DXVK visual defaults, real MSAA, crowd enabled and Android
      camera culling disabled on desktop; A/B visual QA against the Wine+DXVK
      oracle is pending.
- [ ] Garage entry (B4): a hang was reported; it was not reproduced in the
      last test and has not been retested since.
- [ ] Reflections (B3): pending verification.
- [x] Widescreen/HUD (B6): 16:9 native backbuffer, widescreen FOV/HUD hooks and letterboxed presentation on resized windows.
- [ ] Compare behaviour against the Windows/Wine oracle across the board (the
      input dispatch chain was already compared A/B with the real game).

## v0.5 — NFSU2-specific features

- [ ] Regional cars (Peugeot 106, Opel Corsa).
- [x] Widescreen fixes, minimap/speedometer placement.
- [ ] Gamepad/touch layouts (the player already reads `.amgp` profiles and
      `padmap`/`padbuttonmap`).

## Later — platform targets

- [ ] Android: platform backends (audio, input/touch) and its own build.
- [ ] Windows: build and platform backends.

No timestamps are promised: each milestone closes only with a verified gate.
