# Runtime

Runtime invitado portable y HLE propio de NFSU2.

- `guest_runtime.cpp`: memoria invitada, carga PE, dispatch, HLE y arranque de
  NFSU2.
- `*.inc`: módulos HLE incluidos en esa unidad de compilación.
- `guest_profile.{h,cpp}`: `GameProfile` de NFSU2 consumido por el HLE genérico
  de haldx (rutas, aliases, disc switch, probes regionales, traza de streams,
  clamps/persistencia de registro y tuning de hilos).
- `guest_registry.inc`: HLE de registro propio de NFSU2, separado del kernel
  genérico.
- `guest_input.inc`, `guest_network.inc`, `guest_extra_options.inc`,
  `widescreen.c`: overlays FEng/input, red/lobby, opciones extra y hooks de
  pantalla de NFSU2.
- `guest_hle_generated.inc`: reglas HLE generadas para NFSU2.
- `guest_memory.h`, `guest_heap.h`, `frame_pacer.h`, `runtime_log.h`,
  `guest_bridge_arena.h`, `thunk_code_guard.h`, `audio_resampler.h`,
  `audio_watchdog.h` y `performance_tuner.h`: wrappers de compatibilidad a
  `../haldx/include/haldx/`.
- Los módulos HLE genéricos (`guest_files.inc`, `guest_kernel.inc`,
  `guest_modules.inc`, `guest_audio.inc`, `guest_threads.inc`,
  `guest_win32_*.inc`, charset/formato/recursos y feedback DInput) viven en
  `../haldx/include/haldx/runtime/hle/` y se incluyen textualmente tras las
  cabeceras globales de haldx.

`runtime/` conserva el bootstrap del runtime/PE, el `GameProfile`, la política
de registro y los hooks específicos de NFSU2; los mecanismos genéricos viven en
`../haldx`. Los artefactos locales de ejecución no se versionan.
