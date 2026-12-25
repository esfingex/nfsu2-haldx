# Límites de publicación — nfsu2-haldx

Este repositorio contiene **código fuente original** (MIT) y la receta para
construir el cartucho con una copia legal del juego. No incluye el juego.

## Nunca publicar

- `gen/`: C liftado desde `SPEED2.EXE`, derivado de código propietario. Se
  genera localmente.
- Datos o binarios del juego: `SPEED2.EXE`, `CARS/`, `FRONTEND/`, `GLOBAL/`,
  `LANGUAGES/`, `MOVIES/`, `NIS/`, `SOUND/`, `TRACKS/`, `SDATA/`, `CREDITS/`,
  `SUBTITLES/`, `memcard/`, `speech/`, `pfdata/`, `NFSUG2_DISK*`, `.vp6`,
  `.bun`, `.big`, `.bin`, `.iso`, etc.
- Fragmentos locales ignorados: `**/guest_network_local.inc`,
  `**/guest_lobby_patch_local.inc` (redirección online y parche de lobby; el
  modo un jugador no los necesita).
- `work/`, `build/`, `scratch/`, logs, screenshots y crash dumps.

## Publicación segura

`scripts/export_release.sh` genera un tarball source-only en `work/release/`
con los archivos trackeados y sin historia de git. Valida rutas prohibidas y
assets antes de empaquetar. Para publicar, usar el tarball o un repositorio
nuevo creado desde él; no publicar un historial que contenga `gen/` o archivos
prohibidos.

La licencia del código propio es **MIT** (`LICENSE`). Ver
`THIRD_PARTY_NOTICES.md` para dependencias, límites del contenido del juego y
la marca. Mantener ambos archivos en cualquier redistribución del código.

El código público incluye la **receta** para que cada dueño del juego pueda
construirlo localmente:

- `scripts/lift_game.sh`: normaliza `SPEED2.EXE`, escanea seeds, cataloga,
  levanta a `gen/`, compila e instala.
- `lift.conf` y `config/{hooks,overrides,exclude}.txt`: parámetros del lift.
- Los drivers de lift (`normalize_exe.py`, `run_lift.py`, `haldx_lift.py`) y
  los parches de `pcrecomp` están en `../haldx`.
- `patches/graphics_cache/`: parche opcional del crate Rust compartido
  `libgraphics_cache.so` (el guard en C++ cubre librerías viejas).
- `config/` contiene direcciones/metadata de interoperabilidad, no código del
  juego.

## Telemetría

`telemetry` (`NFSU2_TELEMETRY`) está **apagada por defecto**. Encendida escribe
diagnóstico local en `work/action.log` y `work/crash/`; no envía nada fuera de
la máquina.

## Límite conocido

`pcrecomp` no modela 3DNow!: el lift deja sitios `RECOMP_UNIMPL("3dnow ...")`.
CPUID no anuncia 3DNow!, así que el juego usa las rutas MMX/SSE/SSE2. Es una
deuda futura de compatibilidad, no un requisito de rendimiento.
