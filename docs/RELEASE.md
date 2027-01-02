# Límites de publicación — nfsu2-haldx

Este repositorio contiene **código fuente original** (MIT) y la configuración
para construir el cartucho con una copia legal del juego. No incluye el juego.

## Nunca publicar

- Datos o binarios del juego: `SPEED2.EXE`, `CARS/`, `FRONTEND/`, `GLOBAL/`,
  `LANGUAGES/`, `MOVIES/`, `NIS/`, `SOUND/`, `TRACKS/`, `SDATA/`, `CREDITS/`,
  `SUBTITLES/`, `memcard/`, `speech/`, `pfdata/`, `NFSUG2_DISK*`, `.vp6`,
  `.bun`, `.big`, `.bin`, `.iso`, etc.
- Artefactos locales de ejecución y archivos preparados fuera de git.
- `mods/` (packs y assets locales de mods; cada usuario los descarga aparte).
- Fragmentos locales ignorados: `**/guest_network_local.inc`,
  `**/guest_lobby_patch_local.inc` (redirección online y parche de lobby; el
  modo un jugador no los necesita).
- `work/`, `build/`, `scratch/`, logs, screenshots y crash dumps.

## Publicación segura

`scripts/export_release.sh` genera un tarball source-only en `work/release/`
con los archivos trackeados y sin historia de git. Valida rutas prohibidas y
assets antes de empaquetar. Para publicar, usar el tarball o un repositorio
nuevo creado desde él; no publicar un historial que contenga archivos
prohibidos.

La licencia del código propio es **MIT** (`LICENSE`). Ver
`THIRD_PARTY_NOTICES.md` para dependencias, límites del contenido del juego y
la marca. Mantener ambos archivos en cualquier redistribución del código.

## Alcance del código público

El repositorio incluye las fuentes del cartucho, la integración con `haldx`, la
configuración, los tests y los scripts de build y verificación. Las herramientas
genéricas de plataforma viven en `haldx`.

- `scripts/prepare.sh`, `scripts/prepare_dxvk.sh` y
  `scripts/lift_game.sh`: preparación de dependencias, DXVK Native, lift local,
  build e instalación del juego.
- `scripts/play.sh`, `scripts/doctor.sh`, `scripts/check.sh`,
  `scripts/qa_static.sh`, `scripts/install.sh` y `scripts/save-editor.sh`:
  lanzamiento, diagnóstico de instalación, gates, instalación de escritorio y
  editor de guardado.
- `runtime/flac_decoder.*`, `runtime/ea_music.*`, `runtime/music_player.*`,
  `runtime/ea_trax_music.*` y `runtime/ea_trax_hook.c` son código propio (MIT,
  con la atribución MIT de `th0mk/nfsu2-web` para las direcciones/enganche de
  EA Trax indicada en `THIRD_PARTY_NOTICES.md`); `libFLAC` y `libmpg123` se
  enlazan como dependencias externas del sistema y no se redistribuyen. El
  fallback de temas originales lee `SDATA/sdat.viv` de la copia legal del
  usuario en runtime; no se incluyen audio ni datos del juego.
- Documentación pública: `README.md` y `docs/` (arquitectura, contrato,
  mods/PostFX/LUT, hoja de ruta y límites de publicación).
- `config/` contiene configuración y metadata de interoperabilidad, no código
  del juego.
- `patches/graphics_cache/`: parche opcional del crate Rust compartido
  `libgraphics_cache.so` (el guard en C++ cubre librerías viejas).

## Telemetría

`telemetry` (`NFSU2_TELEMETRY`) está **apagada por defecto**. Encendida escribe
diagnóstico local en `work/action.log` y `work/crash/`; no envía nada fuera de
la máquina.

## Límite conocido

El runtime no implementa 3DNow!: el juego usa las rutas MMX/SSE/SSE2. Es una
deuda futura de compatibilidad, no un requisito de rendimiento.
