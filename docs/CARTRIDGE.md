# Cartridge contract

The cartridge exports exactly one C symbol:

```c
HALD_X_CARTRIDGE_API const haldx_cartridge_desc* haldx_cartridge_get_desc(void);
```

The descriptor carries metadata and callbacks:

```c
typedef struct haldx_cartridge_desc {
    uint32_t struct_size;
    const char* id;       /* "nfsu2" */
    const char* name;     /* "Need for Speed: Underground 2" */
    const char* version;
    void* user;
    haldx_status (*init)(void* user, haldx_ctx* ctx);
    haldx_status (*tick)(void* user, haldx_ctx* ctx, double dt_seconds);
    void (*shutdown)(void* user, haldx_ctx* ctx);
} haldx_cartridge_desc;
```

## Current state

The same descriptor serves two builds:

- **Active runtime** (`NFSU2_WITH_RUNTIME=ON`, the default when `gen/` and the
  pcrecomp headers exist): `init` reads `NFSU2_GAME_ROOT`, checks for
  `SPEED2.EXE` and calls `connectGuestRuntime()`, which creates the guest
  memory, maps the PE, resolves the imports to the HLE and runs the guest
  entry point. `tick` logs the boot status every 60 ticks and `shutdown`
  asks the runtime to stop.
- **Stub** (no `gen/` or no pcrecomp headers): `init` only validates the game
  root and warns, `tick` logs every 60 ticks and `shutdown` logs the tick
  count.

The cartridge loaded through `haldx-console` is headless: it runs the real
CRT, the guest threads and the registry/file HLE, and stops at the D3D9
boundary (`HLE pending: d3d9.dll!Direct3DCreate9`) because the D3D9 bridge is
only compiled into the player. The interactive path is the Linux player
(`linux/player`, SDL3 + DXVK Native), which links the same runtime with the
D3D9 → DXVK Native bridge enabled.

## Game root

The game files are user-provided and never copied into this repository.

```bash
export NFSU2_GAME_ROOT="/path/to/Need for Speed Underground 2"
```

Expected contents include `SPEED2.EXE`, `GLOBAL/`, `CARS/`, `TRACKS/`,
`SOUND/`, `MOVIES/`, `SDATA/`.

## Lifted C

`gen/` holds the output of `pcrecomp`:

- `recomp_0000.c` … `recomp_0069.c`
- `recomp_funcs.h`
- `recomp_dispatch.c`
- `recomp_imports.c`
- `lift_stats.json`

It is compiled into the cartridge (`nfsu2_guest`) and into the Linux player
whenever the runtime is enabled. It stays local: the lifted code derives from
the proprietary executable and is never committed (see `README.md`).

## Future manifest

A `config/nfsu2.ini` will carry offsets, widescreen/HUD options, input mappings
and the asset root. The descriptor remains the executable contract.
