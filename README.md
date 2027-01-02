# nfsu2-haldx

**Cartucho de Need for Speed: Underground 2 para la consola [haldx](../haldx).**

Este repositorio **no es la consola**: es el cartucho del juego. Contiene el
`GameProfile` de NFSU2, el runtime del invitado y los hooks/parches propios del
juego. haldx aporta el ABI C, el cargador de cartuchos, el HLE genérico, la
plataforma D3D9 → DXVK y el host SDL3.

> Estado: el juego arranca, muestra intros, menús, mundo libre y carrera con el
> player Linux (SDL3 + DXVK Native). Incluye mods locales opcionales (texturas
> `.tpf`, overlays, PostFX con presets/LUT y mods nativos), editor gráfico de
> guardado con métricas de física y backups, y scripts de compilación/instalación
> asistidos por sistema operativo. Sin los artefactos locales de ejecución, el
> cartucho compila como stub. QA manual general satisfactoria; quedan mejoras
> opcionales de paridad visual, reflejos/garaje y plataformas.

Video de demostración: <https://www.youtube.com/watch?v=lSNbAA0Vp5Q>

## Requisitos

- Linux (el player usa SDL3 + DXVK Native; es Linux-first).
- Una copia legal del juego en una carpeta con `SPEED2.EXE` (no se incluye).
- `haldx` clonado al lado de este repo (`../haldx`).
- El tarball de DXVK Native
  (`dxvk-native-3.1.1-steamrt-sniper.tar.gz`).
- Conexión a internet la primera vez (paquetes del sistema, `pcrecomp` y
  DXVK Native).

## 1. Preparar el juego (una vez)

```bash
# En una carpeta nueva con ambos repos lado a lado:
git clone https://github.com/esfingex/haldx.git haldx
git clone https://github.com/esfingex/nfsu2-haldx.git
cd nfsu2-haldx
./scripts/prepare.sh \
  --game-root "/ruta/Need for Speed Underground 2" \
  --dxvk-tarball ~/Descargas/dxvk-native-3.1.1-steamrt-sniper.tar.gz
```

`prepare.sh` primero muestra el plan y pide confirmación (se puede saltear con
`--yes`):

- instala las dependencias del sistema que falten;
- compila e instala `haldx` en `~/.local/share/haldx` y enlaza sus binarios en `~/.local/bin`;
- extrae DXVK Native en `work/dxvk-native`;
- analiza tu copia legal `SPEED2.EXE`, levanta el código C local con `pcrecomp`
  + los parches de `haldx` (`gen/`) si falta, sin modificar tu carpeta del juego;
  la catalogación usa workers en paralelo (`--jobs N` / `HALDX_LIFT_JOBS`) y
  produce el mismo `catalog.json`;
- compila el cartucho/player con paralelismo automático según CPU y RAM
  (`--jobs N` lo fija a mano) y lo instala en `~/.local/share/nfsu2-haldx`
  (lanzador `bin/nfsu2-player` y entrada de escritorio).

Lo generado en `gen/` y `work/` queda solo en tu equipo y no se sube a GitHub.
Todas las opciones están en `./scripts/prepare.sh --help`.

Tiempos esperados (referencia: 28 hilos / 62 GiB, `--jobs 10`, clon limpio con
el `SPEED2.EXE` v1.3 y DXVK Native ya extraído):

| Etapa | Frío (sin `catalog.json`) | Con `--reuse-catalog` |
|---|---|---|
| Normalizar + seeds vtable/RTTI | ~122 s | ~122 s |
| Catálogo de funciones | ~95 s | 0 s (reutiliza `catalog.json`) |
| Lift a `gen/` (97 TUs, 27.742 funciones) | ~167 s | ~158 s* |
| Configure, build e instalación | ~6–7 min (~401 s) | ~6–7 min |
| Total | **784 s (~13:04)** medido | ~11,3 min estimado |

* Medido en corrida aislada `haldx_lift.py --reuse-catalog`: 279,6 s incluyendo
normalización, seeds y lift (158 s), sin rebuild. En un solo proceso la
catalogación tardaba ~7,5 min (451 s); con workers el total frío baja de ~20 min
a ~13 min sin cambiar `catalog.json`.

Para recompilar cambios de código con todo ya preparado:

```bash
./scripts/prepare.sh --skip-deps --skip-haldx --skip-lift
```

Si falta `haldx` instalado en `~/.local/share/haldx` (o `--haldx-prefix`), los
scripts lo avisan y muestran cómo instalarlo:
`../haldx/scripts/prepare.sh` (o `../haldx/scripts/install.sh --prefix ~/.local/share/haldx`).

> En distribuciones sin SDL3 de desarrollo reciente (por ejemplo
> Debian/Ubuntu antiguos), instalá SDL3 3.2+ y las herramientas de compilación
> a mano y volvé a correr el script con `--skip-deps`.

## 2. Jugar

```bash
./scripts/play.sh
# o pasando el ejecutable del juego:
./scripts/play.sh "/ruta/al/juego/SPEED2.EXE"
```

`play.sh` usa el build local si existe; si no, ejecuta el juego instalado
(`~/.local/share/nfsu2-haldx/bin/nfsu2-player` o la entrada de escritorio). Si
todavía no preparaste el juego, avisa y muestra el comando de preparación.
El cartucho lee `nfsu2-player.conf` (o `NFSU2_CONFIG`); copiá el ejemplo y
completá `game_root` y `language` si hace falta:

```bash
cp nfsu2-player.conf.example nfsu2-player.conf
```

Para revisar la instalación antes de jugar sin modificar nada:

```bash
./scripts/doctor.sh
# o desde la instalación de escritorio:
~/.local/share/nfsu2-haldx/bin/nfsu2-doctor
```

El diagnóstico comprueba configuración, `SPEED2.EXE`, haldx/DXVK, build local
o instalado, bibliotecas de runtime, herramientas de desarrollo y manifiestos
de mods (archivos faltantes y conflictos), mostrando sugerencias para cada
`[FAIL]`/`[WARN]`. Sale con código 1 si hay errores y `--strict` también falla
ante avisos. Opciones: `--prefix`, `--haldx-prefix`, `--dxvk-root`,
`--game-root`, `--mods-dir`, `--config` y `--help`.

### Ajustes visuales sin tocar archivos del juego

El registro HLE del juego persiste sus opciones en `nfsu2_registry.dat` (dentro
de la carpeta del juego; migra automáticamente el viejo
`android_registry.dat`). Para probar cambios sin editar ese archivo, usá estas
variables de entorno o sus claves equivalentes en `nfsu2-player.conf`:

```text
NFSU2_LIGHT_STREAKS / light_streaks       (rayas de luces)
NFSU2_LIGHT_GLOW / light_glow             (halo/bloom)
NFSU2_OVERBRIGHT / overbright             (sobre-brillo)
NFSU2_MOTION_BLUR / motion_blur           (motion blur)
NFSU2_BLEACH_BYPASS / bleach_bypass       (bleach bypass)
NFSU2_FOG / fog, NFSU2_HORIZON_FOG / horizon_fog
NFSU2_DEPTH_OF_FIELD / depth_of_field
NFSU2_CAR_HEADLIGHTS / car_headlights
```

Aceptan `0/1`, `off/on`, `false/true`; si no están definidas se usa el valor
guardado del juego. Son overrides **en memoria** (no escriben el registro). Para
diagnóstico de pantallas FEng: `NFSU2_FENG_TRACE=1` / `feng_trace = 1` registra
en `work/action.log` las pantallas activas y los cierres `feng hide`.

Los mods locales (por ejemplo texturas `.tpf`) se colocan en `mods/`; ver
[docs/MODS.md](docs/MODS.md). Para el host headless de contrato:

```bash
haldx-console --project . --ticks 3 \
  --game-root "/ruta/Need for Speed Underground 2"
```

## Qué es `work/` (y por qué no está en GitHub)

`work/`, `gen/` y `build/` son locales y están en `.gitignore`: contienen
derivados de tu copia legal del juego (código liftado, ejecutable de análisis,
capturas, logs) y artefactos de compilación que no deben publicarse. **No hace
falta subirlos para compilar en otro equipo**: se regeneran al correr
`./scripts/prepare.sh` con la copia del juego y el tarball de DXVK Native.

| Ruta local | Cómo se genera | ¿Necesaria para compilar? |
|---|---|---|
| `work/dxvk-native/` | `scripts/prepare_dxvk.sh <tarball>` (lo llama `prepare.sh`) | Sí, desde tu tarball de DXVK Native |
| `work/pcrecomp-upstream/`, `work/pcrecomp-patched/` | `scripts/lift_game.sh` clona upstream y aplica los parches de `../haldx/patches/pcrecomp` | Sí, automático |
| `gen/` | `scripts/lift_game.sh` a partir de tu `SPEED2.EXE` | Sí, automático (requiere tu copia legal) |
| `work/rust-target/release/libgraphics_cache.so` | opcional (crate externo + `patches/graphics_cache/`) | No: sin él se usa el fallback C++ (funciona, más lento) |
| `work/catalog.json`, `work/forge/`, `work/funcional/`, `work/action.log`, capturas, `work/release/` | resultados de lift, tests, QA y publicación | No |

En otro equipo alcanza con clonar `haldx` y `nfsu2-haldx`, tener tu copia legal
del juego y el tarball de DXVK Native, y ejecutar `./scripts/prepare.sh` con
`--game-root` y `--dxvk-tarball`.

## Preparación manual (avanzada)

```bash
# 1. Dependencias (ejemplo Arch/CachyOS; usá el gestor de tu distro)
sudo pacman -S --needed base-devel clang cmake ninja git pkgconf python python-pip \
  zlib flac mpg123 sdl3 vulkan-icd-loader rust

# 2. DXVK Native
scripts/prepare_dxvk.sh ~/Descargas/dxvk-native-3.1.1-steamrt-sniper.tar.gz

# 3. haldx (si no usás scripts/prepare.sh del vecino)
../haldx/scripts/prepare.sh --skip-deps \
  --prefix ~/.local/share/haldx \
  --dxvk-include "$PWD/work/dxvk-native/usr/include/dxvk"
# o, con haldx ya compilado:
../haldx/scripts/install.sh --prefix ~/.local/share/haldx

# 4. Levantar, compilar e instalar NFSU2
scripts/lift_game.sh --game-root "/ruta/Need for Speed Underground 2" \
  --haldx-prefix ~/.local/share/haldx

# Gates: análisis estático, build, ctest y carga headless del cartucho
scripts/check.sh
```

Si el entorno local ya dispone de los artefactos de ejecución, CMake habilita
el runtime completo; si faltan, genera un cartucho stub válido para pruebas de
contrato.

## Mods y herramientas locales

- **Mods locales** en `mods/` (nunca en git): paquetes de texturas TexMod
  (`.tpf`), overlays de archivos, PostFX con presets y LUT de color, música
  propia en FLAC integrada de forma nativa al stream EA Trax del juego (con
  playlists FE/IG, volumen y pausa del juego, fallback al tema original, y
  reproductor independiente/aleatorio opcional) y mods nativos (`no2_regen`,
  `fe_lights`, `unique_visuals`, `rubberband` y `drag_steering`). Ver formato,
  ejemplos y claves en [docs/MODS.md](docs/MODS.md) y
  [docs/SOUNDTRACK.md](docs/SOUNDTRACK.md).
- **Preservar el juego original:** todos los mods son opt-in. En la
  configuración local recomendada `no-rubberband` y `drag-steering` quedan
  desactivados (`enabled = 0`) para no alterar la IA ni la conducción original;
  Redux HD y los assets de PostFX/LUT se consiguen aparte.
- **Editor de guardado:** `./scripts/save-editor.sh` abre la interfaz gráfica
  (pestañas por auto, categorías bloqueadas/editables, métricas de física,
  optimización de reglaje con piezas actuales, backups y restauración). El CLI
  `tools/save_tool.py` ofrece las mismas operaciones y limpieza de perfiles.
- **Publicación:** `scripts/export_release.sh` genera el tarball source-only en
  `work/release/` sin assets ni historia de git; ver
  [docs/RELEASE.md](docs/RELEASE.md).

### Instalación de escritorio manual

`scripts/prepare.sh` ya la hace al final; si querés invocarla aparte:

```bash
scripts/install.sh --prefix ~/.local/share/nfsu2-haldx \
  --game-root "/ruta/Need for Speed Underground 2"
```

Instala `haldx`, el cartucho, el manifiesto, el player de compatibilidad, el
lanzador `bin/nfsu2-player`, el editor `bin/nfsu2-input` y el diagnóstico
`bin/nfsu2-doctor`. El editor gráfico de guardado es
`./scripts/save-editor.sh` (ver [docs/MODS.md](docs/MODS.md)).

Para gamepads: el player usa SDL3 directamente (basta conectar el mando; se
mapea con `bin/nfsu2-input` o `padmap`/`padbuttonmap`). Si usás AntiMicroX o
teclado virtual, configurá `/dev/uinput` con:

```bash
scripts/setup_uinput.sh              # módulo + regla udev + grupo input
scripts/install.sh --with-uinput     # lo hace durante la instalación
scripts/install.sh --with-antimicrox # instala AntiMicroX y configura uinput
```

Ver [docs/INPUT.md](docs/INPUT.md) para permisos, `/dev/uinput`, detección de
mandos, AntiMicroX y diagnóstico de errores.

### Harness funcional

```bash
scripts/test_funcional.sh
scripts/test_funcional.sh tests/funcional/frontend.conf
```

Corre el player bajo Xvfb con una línea de tiempo de teclas y valida
escenarios de `tests/funcional/*.conf`. Los reportes quedan en
`work/funcional/<fecha>-<escenario>/`.

## Configuración y telemetría

Las opciones principales se documentan en `nfsu2-player.conf.example`:
`game_root`, `language`, `region`, `skip_movies`, `no_audio`, `keymap`,
`padmap`, `log_level`, `telemetry`, `antimicrox_profile`, etc.

La telemetría local (`work/action.log` y `work/crash/`) está **apagada por
defecto**; se activa con `telemetry = 1` o `NFSU2_TELEMETRY=1` y nunca envía
datos fuera de la máquina. Las líneas `perf` incluyen `fps`, `avg_ms`,
`cpu_ms`, `d3d_ms`, `present_ms`, `calls`, `thunk_ms`, `thunk_calls`,
`audio_ms`, `audio_calls`, `policy`, `tune` y `music=` (fuente `ea`/`player`/
`game`, tema `trk`, si el tema actual tiene FLAC `flc`, estado de decodificación
`st`, fallback `fb`, silencio del stream original `muted`, temas mapeados `map`
y, para el reproductor independiente, contexto `ctx`, reproducción `play` y
cola `ready`), útiles para diagnosticar rendimiento y correlacionar audio.
Cuando una ventana supera 200 ms aparece además una línea `spike` con tiempos
de hash/decodificación TPF, caché de texturas, bytes/tiempos de I/O HLE y una
línea `guest_prof` (`scope=spike`) con las funciones liftadas más muestreadas
durante el pico. Las ventanas lentas sostenidas (`avg_ms > 20` o menos de 50
FPS, aunque no tengan un pico >200 ms) emiten también `guest_prof` con
`scope=slow` sobre toda la ventana de 3 s, incluyendo `avg_ms`, `fps`,
`max_ms`, contadores `slow16`/`slow33`, `flow`/`gm`/`rt` y el mismo estado
`music=` (perfilador por `g_cur_func` activo con telemetría;
`NFSU2_PROFILE_INTERVAL_US` ajusta el intervalo). Para un desglose de métodos
D3D9, activar `NFSU2_PROFILE_BRIDGE=1`.

## Estructura

```
src/cartridge.cpp   ABI del cartucho (descriptor + entrada interactiva)
runtime/            runtime invitado, GameProfile de NFSU2, registro y hooks
linux/              player/glue SDL3, input_mapper y overrides de escritorio
android/            fuentes Android aisladas (no se compilan en Linux)
config/             configuración y parámetros locales
work/               artefactos locales regenerables (DXVK, pcrecomp, logs; gitignored)
docs/               arquitectura, contrato, roadmap y publicación
scripts/            play.sh, doctor.sh, check.sh, qa_static.sh, install.sh…
tests/              tests CTest y escenarios funcionales
```

## Próximos pasos

1. QA manual de cierre/reapertura de pausa, mapa y SMS, y de submenús FEng.
2. Paridad visual con la versión original.
3. Verificar reflejos y entrada al garaje.
4. Backends Android/Windows.

## Documentación

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): capas, runtime y separación
  respecto de `haldx`.
- [docs/CARTRIDGE.md](docs/CARTRIDGE.md): contrato del cartucho, `game_root`,
  manifiesto y compilación/instalación.
- [docs/INPUT.md](docs/INPUT.md): gamepads, `nfsu2-input`, AntiMicroX y
  `/dev/uinput` (módulo, udev, permisos y errores comunes).
- [docs/MODS.md](docs/MODS.md): mods de texturas, overlays, PostFX/LUT, música
  propia en FLAC, mods nativos, editor de guardado y `save_tool.py`.
- [docs/SOUNDTRACK.md](docs/SOUNDTRACK.md): catálogo real de 27 pistas EA Trax
  (FE/IG) y reglas de mapeo de archivos FLAC.
- [docs/ROADMAP.md](docs/ROADMAP.md): estado y próximos pasos.
- [docs/RELEASE.md](docs/RELEASE.md): límites de publicación y tarball
  source-only.
- [`../haldx/docs/GRAPHICS.md`](../haldx/docs/GRAPHICS.md): puente D3D9 → DXVK
  y hooks genéricos de texturas/post-procesado que consume el cartucho.

Ver [docs/ROADMAP.md](docs/ROADMAP.md), [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) y [docs/MODS.md](docs/MODS.md).

## Agradecimientos

- **Awesome Mods** (`epicawesomemods`) por **Need for Speed Underground 2 Redux
  HD Textures** («ReduxHD»), el paquete de texturas HD que se puede usar como
  mod local opcional. Publicado en
  <https://www.nexusmods.com/needforspeedunderground2/mods/13>; no se
  redistribuye en este repositorio y cada usuario lo descarga desde su página
  original respetando sus condiciones. Ver [docs/MODS.md](docs/MODS.md).

## Licencia

MIT para el código de este repositorio. Ver [`LICENSE`](LICENSE) y
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md). Los archivos del juego no se
distribuyen. Need for Speed es una marca de Electronic Arts; este proyecto no
está afiliado a EA.
