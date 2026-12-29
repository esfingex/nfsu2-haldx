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
- Una copia legal del juego en una carpeta propia (no se incluye aquí).
- Conexión a internet la primera vez si el script debe instalar paquetes o
  clonar/levantar el juego.
- Un tarball de DXVK Native (`dxvk-native-3.1.1-steamrt-sniper.tar.gz`); el
  bootstrap lo extrae automáticamente en `work/dxvk-native`.
- `libFLAC` y `libmpg123` con cabeceras (`flac`/`mpg123` en Arch,
  `libflac-dev`/`libmpg123-dev` en Debian/Ubuntu, `flac-devel`/`mpg123-devel`
  en Fedora/openSUSE, `flac-dev`/`mpg123-dev` en Alpine,
  `libflac-devel`/`mpg123-devel` en Void) para música propia en FLAC integrada
  a EA Trax y el fallback/aleatorio del reproductor independiente desde
  `SDATA/sdat.viv`; el bootstrap los instala.
- `haldx` como checkout vecino (`../haldx`); el bootstrap también lo compila e
  instala. Si ya lo tenés instalado, podés usar `--skip-haldx --haldx-prefix`.

Los artefactos locales de ejecución no se distribuyen con el repositorio y
quedan fuera de git.

## Compilación e instalación rápida

Con el repositorio `haldx` clonado al lado de `nfsu2-haldx`:

```bash
cd /ruta/a/nfsu2-haldx
./scripts/bootstrap.sh \
  --game-root "/ruta/Need for Speed Underground 2" \
  --dxvk-tarball ~/Descargas/dxvk-native-3.1.1-steamrt-sniper.tar.gz
```

El script:

1. Detecta el sistema operativo/gestor de paquetes e instala las librerías de
   compilación (clang, cmake, ninja, git, python3, zlib, SDL3, Vulkan loader,
   etc.) y los módulos Python `capstone`/`pefile`.
2. Compila e instala `haldx` (Release) en `../haldx-install`.
3. Extrae DXVK Native en `work/dxvk-native`.
4. Levanta `SPEED2.EXE` (si falta `gen/`) con `scripts/lift_game.sh`, compila el
   cartucho/player y lo instala en `~/.local/share/nfsu2-haldx` como juego de
   escritorio.

Para lanzar el juego al terminar, agregá `--run`. Si solo querés recompilar
cambios de código ya con todo instalado:

```bash
./scripts/bootstrap.sh --skip-deps --skip-haldx --skip-lift
```

Opciones principales: `--prefix DIR` (instalación del juego), `--haldx-prefix
DIR`, `--haldx-source DIR`, `--pcrecomp DIR`, `--jobs N`, `--force`
(regenerar `gen/`), `--no-install`, `--skip-deps`, `--skip-haldx`,
`--skip-lift`, `--run`. Ver `scripts/bootstrap.sh --help`. Si `haldx` no está
instalado en `../haldx-install` (o en `--haldx-prefix`), los scripts
(`bootstrap.sh`, `check.sh`, `install.sh`, `lift_game.sh`, `play.sh`) lo avisan
y muestran el instalador: `../haldx/scripts/install.sh --prefix <prefijo>`.

> En distribuciones sin paquete SDL3 reciente (por ejemplo Debian/Ubuntu
> antiguos) instalá SDL3 3.2+ y las herramientas de compilación manualmente y
> ejecutá de nuevo el script con `--skip-deps`.

### Pasos manuales equivalentes

```bash
# 1. Dependencias (ejemplo Arch/CachyOS; usá el gestor de tu distro)
sudo pacman -S --needed base-devel clang cmake ninja git pkgconf python python-pip \
  zlib flac mpg123 sdl3 vulkan-icd-loader rust

# 2. DXVK Native
scripts/prepare_dxvk.sh ~/Descargas/dxvk-native-3.1.1-steamrt-sniper.tar.gz

# 3. haldx (si no usás scripts/bootstrap.sh del vecino)
../haldx/scripts/bootstrap.sh --skip-deps \
  --prefix ../haldx-install \
  --dxvk-include "$PWD/work/dxvk-native/usr/include/dxvk"
# o, con haldx ya compilado:
../haldx/scripts/install.sh --prefix ../haldx-install

# 4. Levantar, compilar e instalar NFSU2
scripts/lift_game.sh --game-root "/ruta/Need for Speed Underground 2" \
  --haldx-prefix ../haldx-install

# Gates: análisis estático, build, ctest y carga headless del cartucho
scripts/check.sh
```

Si el entorno local ya dispone de los artefactos de ejecución, CMake habilita
el runtime completo; si faltan, genera un cartucho stub válido para pruebas de
contrato.

## Ejecutar

El cartucho lee `nfsu2-player.conf` (o `NFSU2_CONFIG`). Copiá el ejemplo y
completá `game_root` (y `language` si corresponde):

```bash
cp nfsu2-player.conf.example nfsu2-player.conf
```

La forma más simple de lanzar el build local:

```bash
./scripts/play.sh
# o pasando el ejecutable del juego:
./scripts/play.sh "/ruta/al/juego/SPEED2.EXE"
```

`play.sh` configura `LD_LIBRARY_PATH` y llama a `haldx` con el proyecto o con el
manifiesto. También se puede lanzar directamente:

```bash
LD_LIBRARY_PATH="$PWD/build/bin:$PWD/work/dxvk-native/usr/lib" \
  ../haldx-install/bin/haldx --project .

HALDX_CARTRIDGE_PATH="$PWD" \
LD_LIBRARY_PATH="$PWD/build/bin:$PWD/work/dxvk-native/usr/lib" \
  ../haldx-install/bin/haldx "/ruta/al/juego/SPEED2.EXE"
```

El wrapper compatible `./build/bin/nfsu2-player` usa el mismo host y sigue
disponible. Los mods locales (por ejemplo texturas `.tpf`) se colocan en
`mods/`; ver [docs/MODS.md](docs/MODS.md). Para el host headless de contrato:

```bash
../haldx-install/bin/haldx-console --project . --ticks 3 \
  --game-root "/ruta/Need for Speed Underground 2"
```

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

### Instalación como juego de escritorio

```bash
scripts/install.sh --prefix ~/.local/share/nfsu2-haldx \
  --game-root "/ruta/Need for Speed Underground 2"
```

Instala `haldx`, el cartucho, el manifiesto, el player de compatibilidad y el
lanzador `bin/nfsu2-player`. El editor gráfico de remapeo es
`./build/bin/nfsu2-input`. El editor gráfico de guardado es
`./scripts/save-editor.sh` (ver [docs/MODS.md](docs/MODS.md)).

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
`audio_ms` y `audio_calls`, útiles para diagnosticar rendimiento. Para un
desglose de métodos D3D9, activar `NFSU2_PROFILE_BRIDGE=1`.

## Estructura

```
src/cartridge.cpp   ABI del cartucho (descriptor + entrada interactiva)
runtime/            runtime invitado, GameProfile de NFSU2, registro y hooks
linux/              player/glue SDL3, input_mapper y overrides de escritorio
android/            fuentes Android aisladas (no se compilan en Linux)
config/             configuración y parámetros locales
work/               dependencias y artefactos locales (gitignored)
docs/               arquitectura, contrato, roadmap y publicación
scripts/            play.sh, check.sh, qa_static.sh, install.sh…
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
