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

## Current stub

- `init` reads `NFSU2_GAME_ROOT`; if set, checks for `SPEED2.EXE`.
- `tick` only logs every 60 ticks.
- `shutdown` logs the tick count.

It proves the load/lifecycle path but does not execute the game.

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

It is not compiled yet: `haldx` must first provide the guest runtime and HLE.
When it does, the cartridge will link `gen/` and `tick` will call the guest
entry point.

## Future manifest

A `config/nfsu2.ini` will carry offsets, widescreen/HUD options, input mappings
and the asset root. The descriptor remains the executable contract.
