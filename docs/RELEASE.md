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
  `**/guest_files_platform.inc`, `**/guest_network_local.inc`,
  `**/guest_lobby_patch_local.inc`.
- `work/`, `build/`, `scratch/`, logs, screenshots and crash dumps.

## Safe source release

Use `scripts/export_release.sh` (writes a tarball under `work/release/`). It
exports **tracked files only**, rejects forbidden paths/assets and warns if
the current Git history still contains `gen/`. The tarball has no history, so
publish the tarball or a fresh repository created from it; do not publish the
existing `.git` history until it has been rewritten to remove `gen/`.

The clean tree keeps game-specific addresses/offsets and reverse-engineered
interoperability logic; review `README.md`/`LICENSE` and any third-party
notices before a public release. This is not legal advice.

## Runtime telemetry

`telemetry` (config key, `NFSU2_TELEMETRY`) is **off by default**. When on it
writes local diagnostics to `work/action.log` and `work/crash/`; nothing is
sent off the machine.
