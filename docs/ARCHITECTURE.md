# Arquitectura

`nfsu2-haldx` es un **cartucho** de la consola `haldx`; no es la consola.

```
haldx (consola)                      nfsu2-haldx (este repo)
─────────────────                    ───────────────────────
libhaldx + ABI C        <── enlace ─ libnfsu2_cartridge.so
plataforma genérica                  init / tick / shutdown + haldx_cartridge_run
D3D9 → DXVK (haldx::d3d9)            runtime NFSU2 / GameProfile / hooks
SDL3 host (haldx::sdl3_host)         gen/  (C liftado, gitignored)
                                     work/ (lift, gitignored)
```

## Qué va en este repositorio

- `src/cartridge.cpp`: ABI de cartucho (descriptor headless e
  `haldx_cartridge_run` interactivo).
- `runtime/guest_profile.{h,cpp}`: `GameProfile` de NFSU2 (rutas, ejecutable,
  módulos, aliases, probes, clamps y tuning de hilos).
- `runtime/guest_runtime.cpp`: bootstrap del invitado (memoria, carga PE,
  imports, dispatch, tests de arranque).
- `runtime/guest_registry.inc`: HLE de registro específico de NFSU2.
- `runtime/guest_input.inc`, `guest_network.inc`, `guest_extra_options.inc`,
  `widescreen.c`: overlays FEng/input, red/lobby, opciones extra y hooks de
  pantalla de NFSU2.
- `runtime/guest_hle_generated.inc`: reglas HLE generadas para NFSU2.
- `linux/sdl3_host.cpp`: política NFSU2 sobre `haldx::sdl3_host` (fast-start,
  hotkeys de overlay/engage, probes y telemetría).
- `gen/` y `work/`: locales, ignorados por git; nunca se versionan.

## Qué NO va aquí

- La consola, el HLE genérico, el puente D3D9/DXVK, el host SDL3 o el port kit.
  Todo eso vive en `haldx`.
- Assets del juego, `SPEED2.EXE`, texturas, audios o videos.
- Una segunda implementación de un módulo de haldx.

## Frontera de build

El proyecto consume `haldx` como paquete CMake instalado:

```cmake
find_package(haldx 0.1 REQUIRED)
target_link_libraries(nfsu2_cartridge PRIVATE haldx::haldx haldx::d3d9 haldx::sdl3_host)
```

La dependencia es en un solo sentido: `nfsu2-haldx` → `haldx`.

## Por qué el C liftado queda aparte

El C de `gen/` deriva del ejecutable propietario. Se genera localmente desde la
copia legal del usuario, está ignorado por git en ambos proyectos y nunca se
publica. El repositorio guarda la receta (scripts, configuración, parches),
no el payload generado.

## Capas

- **haldx**: ABI, loader, `GameProfile`, HLE genérico, D3D9/DXVK, host SDL3,
  audio/input/config y herramientas de lift.
- **Cartucho**: `GameProfile` de NFSU2, bootstrap del runtime, registro,
  input/FEng, red, opciones extra y widescreen.
- **Plataforma**: `linux/` es el build activo; `android/` queda aislado para
  el port futuro. El núcleo portable no contiene ramas de plataforma.

Los wrappers de cabeceras en `runtime/` (`guest_memory.h`, `guest_heap.h`,
`frame_pacer.h`, `runtime_log.h`, `guest_bridge_arena.h`, `thunk_code_guard.h`,
`audio_resampler.h`) apuntan a `../haldx/include/haldx/`.
