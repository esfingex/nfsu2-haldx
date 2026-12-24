# Release boundaries — nfsu2-haldx

This repository contains **original source code** (MIT) plus local-only
compatibility hooks that are ignored by git. It does not include the game.

## Never publish

- `gen/` — C lifted from `SPEED2.EXE` (proprietary EA/Black Box code). It is
  ignored by git and generated locally from a user-owned copy.
- Game data or binaries: `SPEED2.EXE`, `CARS/`, `FRONTEND/`, `GLOBAL/`,
  `LANGUAGES/`, `MOVIES/`, `NIS/`, `SOUND/`, `TRACKS/`, `SDATA/`, `CREDITS/`,
  `SUBTITLES/`, `memcard/`, `speech/`, `pfdata/`, `NFSUG2_DISK*`, `.vp6`,
  `.bun`, `.big`, `.bin`, `.iso`, etc.
- Local compatibility fragments (ignored by git):
  `**/guest_network_local.inc`, `**/guest_lobby_patch_local.inc` (online
  redirect and lobby patch; single-player does not need them).
  `guest_files_platform.inc` is no longer used: the game's own `foobar`
  developer switch is handled by tracked code in `runtime/guest_files.inc`
  so a user-owned install can boot without a mounted disc.
- `work/`, `build/`, `scratch/`, logs, screenshots and crash dumps.

## Safe source release

The local working repository may keep its own Git history (including old
`gen/` commits) and local compatibility fragments; that is fine for local
development. A **public** release must not ship that history or those files.

Use `scripts/export_release.sh` (writes a tarball under `work/release/`). It
exports **tracked files only**, rejects forbidden paths/assets and warns if
the current Git history still contains `gen/`. The tarball has no history, so
publish the tarball or a fresh repository created from it; do not publish the
existing `.git` history until it has been rewritten to remove `gen/`.

Licensing is **MIT** for this project's original source (`LICENSE`); see
`THIRD_PARTY_NOTICES.md` for external dependencies, the user-supplied game
content boundary and the EA trademark disclaimer. Keep `LICENSE` and
`THIRD_PARTY_NOTICES.md` in any source or binary redistribution.

The public source includes the **recipe** so any game owner can build it
locally:

- `scripts/lift_game.sh` — normalizes the user's `SPEED2.EXE`, scans seeds,
  catalogs/lifts to `gen/`, builds and installs the player.
- `scripts/run_lift.py`, `scripts/normalize_exe.py` — lift driver and PE
  normalizer.
- `patches/pcrecomp/` — 14 patches against pcrecomp `35548b8`.
- `patches/graphics_cache/` — optional fix for the shared Rust
  `libgraphics_cache.so` thunk cache (the C++ runtime guard covers old builds
  and builds without the `.so`).
- `config/hooks.txt`, `config/overrides.txt`, `config/exclude.txt` — lift
  parameters (addresses/metadata only, no game code).

The clean tree still keeps game-specific addresses/offsets and
reverse-engineered interoperability logic; review `README.md`/`LICENSE` and
any third-party notices before a public release. This is not legal advice.

## Compatibility gaps (not release blockers)

- 3DNow! is not modelled by `pcrecomp` (2,890 sites / 78 functions in the
  NFSU2 lift). CPUID does not advertise 3DNow!, so NFSU2 uses the
  MMX/SSE/SSE2 paths; this is a future compatibility-layer item for old games,
  not a runtime/FPS requirement.

## Runtime telemetry

`telemetry` (config key, `NFSU2_TELEMETRY`) is **off by default**. When on it
writes local diagnostics to `work/action.log` and `work/crash/`; nothing is
sent off the machine.
