# Roadmap

## v0.1 — Cartridge scaffold (current)

- [x] Cartridge shared library with the haldx C descriptor.
- [x] `NFSU2_GAME_ROOT` validation for `SPEED2.EXE`.
- [x] Lifted C and work artifacts moved into `gen/` and `work/` (gitignored).
- [x] `find_package(haldx)` build boundary.
- [x] Smoke check through `haldx-console`.

## v0.2 — Vertical slice (done)

- [x] Compile `gen/` into the cartridge.
- [x] Boot the guest entry point through the portable runtime.
- [x] Performs registry/file HLE and stops at `Direct3DCreate9`.
- [ ] Interactive worker loop (init must not block).
- [ ] D3D9 boundary (stub or DXVK).

## v0.2b — HLE separation

- [ ] Move generic memory/PE/dispatch/kernel32/user32 HLE to `haldx`.
- [ ] Keep NFSU2 patches, widescreen and Extra Options in the cartridge.
- [ ] Define the `GameProfile` boundary between console and cartridge.

## v0.3 — Graphics, audio, input

- [ ] D3D9 → DXVK backend from `haldx`.
- [ ] AAudio/desktop audio backend.
- [ ] DirectInput/Android input path.
- [ ] First menu frame.

## v0.4 — Playable

- [ ] Intro, menu, garage, race.
- [ ] Widescreen/HUD and input hooks.
- [ ] Compare behavior against the Windows/Wine oracle.

## v0.5 — NFSU2-specific features

- [ ] Regional cars (Peugeot 106, Opel Corsa).
- [ ] Widescreen fixes, minimap/speedometer placement.
- [ ] Gamepad/touch layouts.

No timestamps are promised: each milestone closes only with a verified gate.
