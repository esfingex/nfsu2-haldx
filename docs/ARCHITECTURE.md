# Architecture

`nfsu2-haldx` is a **cartridge**, not a console.

```
haldx (console)                      nfsu2-haldx (this repo)
─────────────────                    ───────────────────────
libhaldx + C ABI        <── link ──  libnfsu2_cartridge.so
runtime / HLE / gfx                  init / tick / shutdown
generic platform                     NFSU2 hooks + config
                                     gen/  (lifted C, gitignored)
                                     work/ (lift artifacts, gitignored)
```

## What belongs here

- `src/cartridge.cpp` — the haldx cartridge ABI.
- `gen/` — C lifted from `SPEED2.EXE` by `pcrecomp` (27.742 functions,
  ~9M lines). Local only, never committed.
- `work/` — analysis EXE, catalog, seeds and lift logs. Local only.
- `hooks/` — per-game patches (widescreen, HUD, regional cars, input). Future.
- `config/` — offsets, paths and game options. Future.

## What does not belong here

- The console, platform backends, HLE, DXVK integration or Android app. Those
  live in `haldx`.
- Game assets, `SPEED2.EXE`, textures, audio or movies.
- A second implementation of a haldx module.

## Build boundary

This project consumes `haldx` as an installed CMake package:

```cmake
find_package(haldx 0.1 REQUIRED)
target_link_libraries(nfsu2_cartridge PRIVATE haldx::haldx)
```

That keeps the dependency one-way: `nfsu2-haldx` → `haldx`, never the reverse.

## Why the lifted C is separate

The generated C is a derivative of the proprietary executable. It is
gitignored in both projects and produced locally from a legally owned copy.
The cartridge repository owns the *recipe* (scripts, config, hooks), not the
generated payload.

## Transversal extraction

The reusable pieces currently living in this repo (guest memory/PE/dispatch,
Win32 HLE, D3D9 bridge, SDL3 host kit, test harness) and the order to move them
to `haldx` behind a `GameProfile` seam are tracked in
`docs/ARCHITECTURE.md`.


## Separación de plataformas (objetivo)

El núcleo portable (`src/` + `runtime/`) no debe contener lógica exclusiva de
una plataforma ni nuevos `#ifdef __ANDROID__`. Las fuentes de plataforma se
separan en dos árboles independientes que corren sobre el mismo `haldx`:

- `linux/`: player SDL3 + DXVK Native, audio SDL3, `dxvk.conf` Linux, overrides
  de escritorio y `input_mapper` SDL3.
- `android/`: `ANativeWindow`, AAudio, GLES/Vulkan nativo, tuner/contraste
  Android, overrides Android y la UI Android de mapeo cuando se retome.

CMake compila `src/ + runtime/ + linux/` en Linux y `src/ + runtime/ +
android/` en Android. El build Linux no compila fuentes Android. El modelo de
remapeo de input (teclas/botones → DIK/botón invitado, persistencia `keymap`/
`padmap`/`padbuttonmap`) es común y testeable; las interfaces gráficas son
específicas de cada plataforma.
