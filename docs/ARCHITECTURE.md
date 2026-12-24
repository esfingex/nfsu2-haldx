# Architecture

`nfsu2-haldx` is a **cartridge**, not a console.

```
haldx (console)                      nfsu2-haldx (this repo)
─────────────────                    ───────────────────────
libhaldx + C ABI        <── link ──  libnfsu2_cartridge.so
generic platform                     init / tick / shutdown + haldx_cartridge_run
D3D9 → DXVK (haldx::d3d9)            NFSU2 runtime / HLE / hooks + config
SDL3 host kit (haldx::sdl3_host)     gen/  (lifted C, gitignored)
                                     work/ (lift artifacts, gitignored)
```

## What belongs here

- `src/cartridge.cpp` — the haldx cartridge ABI (headless descriptor plus the
  optional `haldx_cartridge_run` interactive entry point).
- `linux/sdl3_host.cpp` — only NFSU2 policy (overlay/engage hotkeys,
  fast-start, scripted key probes, telemetry) on top of `haldx::sdl3_host`.
- `runtime/guest_memory.h`, `guest_heap.h`, `frame_pacer.h`, `runtime_log.h`,
  `audio_resampler.h` — compatibility wrappers to `haldx/runtime` and
  `haldx/port`.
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

The reusable pieces still living in this repo (guest PE/dispatch, Win32 HLE,
test harness) and the order to move them to `haldx` behind a `GameProfile` seam
are tracked in `docs/ARCHITECTURE.md`. The generic D3D9 → DXVK
Native bridge, DXVK window helper and Linux D3D9 platform hooks live in
`haldx` as `haldx::d3d9`; the generic SDL3 window/event/remap/profile/screenshot
host lives in `haldx::sdl3_host`; shared runtime headers live in
`haldx/runtime`. The cartridge injects its game-specific profile values (for
example the retained depth descriptor address) and input policy callbacks.


## Separación de plataformas

El núcleo portable (`src/` + `runtime/`) no contiene lógica exclusiva de una
plataforma ni macros `__ANDROID__`. Las fuentes de plataforma viven en dos
árboles independientes que corren sobre el mismo `haldx`:

- `linux/`: player SDL3 + DXVK Native, audio SDL3, overrides de escritorio y
  `input_mapper` SDL3; el `dxvk.conf` de la raíz es el perfil Linux.
- `android/`: `ANativeWindow`, AAudio, JNI, GLES/Vulkan nativo, tuner/contraste
  Android, overrides Android y la UI Android de mapeo cuando se retome.

`CMakeLists.txt` selecciona la plataforma con `NFSU2_PLATFORM=linux` (el único
build cableado en esta pass; Android queda aislado en `android/` y no se compila
en Linux). Los fragmentos HLE acoplados al runtime se incluyen desde
`linux/platform/*.inc` o `android/platform/*.inc` según la plataforma; los
hooks D3D9 se declaran en `include/haldx/player/d3d9_platform.h` dentro de
`haldx` (`haldx::d3d9`). El modelo de remapeo de input
(`runtime/input_mapping.{h,cpp}`) es común y testeable; las interfaces
gráficas son específicas de cada plataforma.
