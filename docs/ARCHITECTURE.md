# Arquitectura

`nfsu2-haldx` es un **cartucho** de la consola `haldx`; no es la consola.

```
haldx (consola)                      nfsu2-haldx (este repo)
─────────────────                    ───────────────────────
libhaldx + ABI C        <── enlace ─ libnfsu2_cartridge.so
plataforma genérica                  init / tick / shutdown + haldx_cartridge_run
D3D9 → DXVK (haldx::d3d9)            runtime NFSU2 / GameProfile / hooks
SDL3 host (haldx::sdl3_host)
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
- `runtime/mods.{h,cpp}` y `runtime/png_lut.{h,cpp}`: catálogo local de mods
  (`mods/`), manifiestos, overlays, paquetes TexMod `.tpf`, música propia FLAC,
  presets PostFX y lector PNG de LUT.
- `runtime/flac_decoder.{h,cpp}`, `runtime/ea_music.{h,cpp}`,
  `runtime/music_player.{h,cpp}`, `runtime/soundtrack_catalog.{h,cpp}`,
  `runtime/ea_trax_music.{h,cpp}`, `runtime/ea_trax_hook.c` y
  `runtime/audio_bus.h`: decodificación FLAC sin pérdida, catálogo EA Trax de
  27 pistas con mapeo FE/IG, integración nativa con el stream de música del
  juego (`--wrap=sub_004580E0` al arrancar canción y override de
  `0x0072D18D` en el lector de stream), fallback EALayer3 original desde
  `SDATA/sdat.viv` con `libmpg123` y reproductor independiente conectado al
  mezclador PCM del runtime.
- `runtime/native_hooks.c`: hooks de las features nativas (rubberband,
  unique visuals, luces de frontend, drag steering).
- `linux/sdl3_host.cpp`: política NFSU2 sobre `haldx::sdl3_host` (fast-start,
  hotkeys de overlay/engage, probes y telemetría).
- `tools/save_tool.py` y `tools/save_editor_gui.py` (vía
  `scripts/save-editor.sh`): inspección/edición de perfiles de guardado,
  métricas de física, optimización de reglaje, backups y limpieza de autos y
  sidecars de mods.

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

## Artefactos locales

Los artefactos de ejecución preparados localmente no se versionan ni se
distribuyen. El repositorio público conserva el código del cartucho, la
configuración y la integración con haldx; si faltan esos artefactos, el build
genera un cartucho stub válido para pruebas de contrato.

Los mods y sus assets viven en `mods/` (ignorado): el runtime los descubre al
arrancar y aplica texturas, overlays, PostFX/LUT y features nativas en memoria.
La consola aporta las costuras genéricas de D3D9 (`setD3D9TextureOverride` y
`setD3D9PostFx`); el cartucho decide el formato de mods, los presets y las
políticas del juego. Ver [`MODS.md`](MODS.md).

## Compilación

- `scripts/prepare.sh` muestra el plan y pide confirmación, detecta el
  sistema/gestor de paquetes, instala las dependencias, compila e instala
  haldx, prepara DXVK Native y ejecuta el lift/compilación/instalación del
  juego.
- `scripts/lift_game.sh` valida `SPEED2.EXE`, genera `gen/` (local), compila
  el cartucho/player y lo instala.
- `scripts/install.sh` prepara la instalación de escritorio; `scripts/doctor.sh`
  (instalado como `bin/nfsu2-doctor`) diagnostica configuración, runtime,
  dependencias y mods sin modificar nada; `scripts/check.sh` corre los gates de
  build, `ctest` y carga headless.

## Capas

- **haldx**: ABI, loader, `GameProfile`, HLE genérico, D3D9/DXVK, host SDL3,
  audio/input/config y herramientas de plataforma.
- **Cartucho**: `GameProfile` de NFSU2, bootstrap del runtime, registro,
  input/FEng, red, opciones extra y widescreen.
- **Plataforma**: `linux/` es el build activo; `android/` queda aislado para
  el port futuro. El núcleo portable no contiene ramas de plataforma.

Los wrappers de cabeceras en `runtime/` (`guest_memory.h`, `guest_heap.h`,
`frame_pacer.h`, `runtime_log.h`, `guest_bridge_arena.h`, `thunk_code_guard.h`,
`audio_resampler.h`) apuntan a `../haldx/include/haldx/`.
