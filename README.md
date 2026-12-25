# nfsu2-haldx

**Cartucho de Need for Speed: Underground 2 para la consola [haldx](../haldx).**

Este proyecto **no es la consola**. Es el cartucho: el pegamento específico del
juego y el C liftado desde `SPEED2.EXE`. `haldx` aporta el ABI C, el cargador de
cartuchos y los servicios base que ya están compartidos (`haldx::port`:
configuración, mezclador PCM, audio SDL3/watchdog, remapeo de teclas,
tabla DIK y performance tuner), el loader de cartuchos y el estándar
`GameProfile` (`haldx/runtime/game_profile.h`). El HLE Win32 genérico
(kernel/files/audio/threads/window/core/GDI/TAPI/comm/compat/resources/
charset/format/DInput feedback) y la plataforma D3D9 → DXVK
(`haldx::d3d9`) + host SDL3 (`haldx::sdl3_host`) están en `haldx`; este repo
conserva el runtime invitado, el `GameProfile` de NFSU2 y sus hooks/parches.

> Estado: **runtime activo**. El cartucho compila el C liftado junto con un
> runtime de invitado propio (HLE Win32 incluido). Con el player Linux (SDL3 +
> DXVK Native) el juego arranca: cadena de intros, menús, mundo libre (free
> roam) y carrera. Sin `gen/` o sin runtime, el cartucho compila como stub.
>
> Huecos conocidos: la pausa/mapa/mensajes del juego en el mundo libre
> (Escape/Tab/M) ya muestran pantallas FEng nativas desde el hilo invitado
> (`UI_PauseOptionsMain`, `UI_InGame_WorldMap`, `UI_SMS_Mailbox`) con action
> map de menú y listener FEng; las milestones 2026-12-20_1/_2/_4 endurecen el
> cierre nativo de pausa/mapa/SMS (hide FEng real de la help bar compartida),
> el shutdown D3D9, la reapertura de SMS y la paridad visual de escritorio
> (post-proceso original, DXVK con defaults visuales, MSAA real, sin culling
> de cámara Android). Falta la QA manual de una sola carga y la navegación
> interna de submenús FEng (ver `docs/ROADMAP.md` y B14). Existe un
> fallback de pausa del lado del host (solo Escape) aparcado en la rama
> `respaldo-pausa-host`. Reflejos (B3) y entrada al garaje (B4) sin
> reverificar. El HLE genérico vive en `haldx` y el cartucho conserva solo
> las políticas de NFSU2 vía `GameProfile`/`guest_registry.inc`/hooks; ver
> `docs/ARCHITECTURE.md`. El aspecto 16:9 (B6) ya está
> corregido.

## Requisitos

- `haldx` compilado e instalado en un prefijo (por ejemplo `../haldx-install`).
- Los archivos del juego en una carpeta propia (no se incluyen aquí).
- CMake ≥ 3.22 y un compilador C++20. La herramienta validada es clang: un
  build con GCC congela el juego en las intros (CMake lo avisa al configurar).
- `pcrecomp` en commit `35548b8`; los 14 parches viven en
  `../haldx/patches/pcrecomp/` y `scripts/lift_game.sh` los aplica solo si
  partes de un checkout limpio de upstream (también sirve un checkout ya
  parcheado).
- Python 3 con `capstone` y `pefile` (`python3 -m pip install --user capstone pefile`).
- SDL3 de desarrollo (pkg-config `sdl3`) y el paquete DXVK Native
  (`dxvk-native-3.1.1-steamrt-sniper.tar.gz`).
- Para el harness funcional, Xvfb (`xorg-server-xvfb`).

## Build

```bash
# 1. Compila e instala haldx con el puente D3D9 genérico (una vez).
#    -DHALD_X_DXVK_INCLUDE_DIR apunta a los headers de DXVK Native.
cmake -S ../haldx -B ../haldx/build/release \
  -DCMAKE_BUILD_TYPE=Release \
  -DHALD_X_DXVK_INCLUDE_DIR="$PWD/work/dxvk-native/usr/include/dxvk"
cmake --build ../haldx/build/release --parallel
cmake --install ../haldx/build/release --prefix ../haldx-install

# 2. Compila el cartucho y el player (la primera vez compila también el lift)
cmake -S . -B build -DCMAKE_PREFIX_PATH=../haldx-install \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DNFSU2_PCRECOMP=/path/to/pcrecomp
cmake --build build --parallel

# 3. Verificación: gate estático, recompilación, ctest y carga del cartucho
scripts/check.sh
```

`NFSU2_WITH_RUNTIME` se activa solo si existen `gen/recomp_funcs.h` y
`$NFSU2_PCRECOMP/runtime/recomp32/recomp_types.h`. Si no existen, compila el
stub sin runtime.

### Rendimiento del C liftado

El guest se compila con el mismo contrato que el port Android (validado por
`difftest_real.py`): `RECOMP_LOCAL_REGS` (registros en locales),
`RECOMP_MEM_QUAL=` (memoria no `volatile` + `-fno-strict-aliasing`),
`RECOMP_X87_WINDOW` (ventana deslizante de la pila x87), `-fwrapv`,
`-fvisibility=hidden` y `-g0`. `NFSU2_GUEST_LTO` (ThinLTO con Clang + lld)
está **off por defecto** para que el build sea rápido; se puede activar con
`-DNFSU2_GUEST_LTO=ON` para release/medición (el enlace en frío tarda
bastante más). Para medir FPS, activar `telemetry = 1` en
`nfsu2-player.conf` y mirar las líneas `perf fps=... avg_ms=... cpu_ms=...
d3d_ms=... calls=... thunk_ms=... thunk_calls=... audio_ms=... audio_calls=...
flow=... gm=... rt=... overlay=...` en
`work/action.log`; `cpu_ms` es tiempo de CPU del hilo de presentación (si es
mucho menor que `avg_ms`, el juego está esperando/capado, no saturado de
CPU). `thunk_ms`/`thunk_calls` desglosan el tiempo y cantidad de callbacks
generados traducidos por el intérprete/C++ o cache rápida; `audio_ms`/
`audio_calls` miden el callback de audio SDL3 (mezcla PCM + escritura al
stream) por frame. Para desglosar qué métodos D3D9 cuestan más en un modo
lento, correr con `NFSU2_PROFILE_BRIDGE=1` y mirar `Bridge ms/frame by
kind.method` en el log de stderr. `scripts/check.sh` ejecuta primero el gate estático
`scripts/qa_static.sh` (higiene del repo: nada trackeado bajo `gen/`, `work/`,
`build/` o `scratch/`, y cabecera SPDX en todas las fuentes), y después
recompila, ejecuta `ctest` y carga el cartucho en la consola. Usa
`../haldx-install` y `../haldx/build/release/bin/haldx-console` salvo que se
fijen las variables `HALD_X_PREFIX` y `HALD_X_CONSOLE`.

### Desde tu copia del juego (un comando)

Si tenés el juego original (v1.3, `SPEED2.EXE` SHA-256
`f9dd86c054878ce6276beb07c1fd61874f7a1e4bf1f241b084c65b73e24168a7`), el
script hace todo el camino: normaliza el EXE para análisis, escanea seeds de
vtables/RTTI, cataloga las funciones, levanta el C a `gen/`, compila el player
y lo instala:

```bash
# 1. Dependencias (una vez): haldx instalado, pcrecomp, Python, SDL3, DXVK Native
#    git clone https://github.com/sp00nznet/pcrecomp.git ../pcrecomp
#    git -C ../pcrecomp checkout 35548b8   # los 14 parches se aplican solos

# 2. Traspasar el juego y construir/instalar el player
scripts/lift_game.sh \
  --game-root "/ruta/Need for Speed Underground 2" \
  --dxvk-tarball /ruta/dxvk-native-3.1.1-steamrt-sniper.tar.gz \
  --haldx-prefix ../haldx-install

# 3. Jugar (o pasar --run al paso anterior)
~/.local/share/nfsu2-haldx/bin/nfsu2-player
```

El script deja `gen/`, `work/` y `build/` locales e ignorados por git; nada
derivado del juego se sube al repositorio. Opciones útiles: `--check-only`
(valida herramientas/juego/pcrecomp sin levantar), `--reuse-catalog` (reusa
`work/catalog.json` si ya existe), `--no-build`, `--no-install`, `--force`
(regenera `gen/` existente), `--jobs N` (default 2 por memoria) y `--run`.
El catálogo tarda unos minutos y el lift ~2–3 minutos en un equipo de
escritorio. Si el hash de `SPEED2.EXE` no coincide, el script se detiene: la
tabla de hooks y el runtime están fijados a esa build v1.3.

### Cargar el proyecto como cartucho en haldx

El repo incluye `haldx.cartridge` en la raíz (`id = nfsu2`, `executable =
SPEED2.EXE`, `library = build/bin/libnfsu2_cartridge.so`). El ejecutable
principal es `haldx`: acepta un ejecutable de juego, un directorio de
proyecto, el manifiesto o la biblioteca compartida. Si el cartucho exporta la
entrada interactiva `haldx_cartridge_run`, `haldx` corre el juego completo con
ventana y DXVK (el mismo host SDL3 que `nfsu2-player`); si no, cae al ciclo
headless.

```bash
# 1. Pasando la biblioteca o el directorio del proyecto (con nfsu2-player.conf
#    en el directorio actual, o NFSU2_GAME_ROOT en el entorno):
LD_LIBRARY_PATH="$PWD/build/bin" ../haldx-install/bin/haldx build/bin/libnfsu2_cartridge.so
LD_LIBRARY_PATH="$PWD/build/bin" ../haldx-install/bin/haldx --project . \
  --game-root "/ruta/Need for Speed Underground 2"

# 2. Pasando el ejecutable del juego: haldx resuelve el proyecto por el campo
#    executable del manifiesto y usa su carpeta como game_root.
HALDX_CARTRIDGE_PATH="$PWD" LD_LIBRARY_PATH="$PWD/build/bin" \
  ../haldx-install/bin/haldx "/ruta/Need for Speed Underground 2/SPEED2.EXE"

# 3. Host explícitamente headless (contrato de cartucho, sin ventana):
../haldx/build/dev/bin/haldx-console --project . \
  --game-root "/ruta/Need for Speed Underground 2" --ticks 3
```

`scripts/check.sh` usa `haldx-console --project "$PWD"` después de compilar
el cartucho: ejecuta el CRT real, crea los hilos invitados, hace HLE de
registro y ficheros, y se detiene en el límite de D3D9 (`HLE pending:
d3d9.dll!Direct3DCreate9`). Ese camino sigue siendo el gate headless; el
camino gráfico es `haldx` (o el wrapper compatible `nfsu2-player`).

## Ejecutar

`haldx` y el wrapper `nfsu2-player` leen `nfsu2-player.conf` (o
`NFSU2_CONFIG`). La primera vez, copia el ejemplo y rellena `game_root` (y
`language`, si el juego no está en inglés):

```bash
cp nfsu2-player.conf.example nfsu2-player.conf

# Forma simple: ajusta LD_LIBRARY_PATH y lanza haldx con el cartucho.
./scripts/play.sh
# o pasando el ejecutable del juego:
./scripts/play.sh "/ruta/al/juego/SPEED2.EXE"

# Equivalente manual con haldx:
LD_LIBRARY_PATH="$PWD/build/bin:$PWD/work/dxvk-native/usr/lib" \
  ../haldx-install/bin/haldx --project .
HALDX_CARTRIDGE_PATH="$PWD" \
LD_LIBRARY_PATH="$PWD/build/bin:$PWD/work/dxvk-native/usr/lib" \
  ../haldx-install/bin/haldx "/ruta/al/juego/SPEED2.EXE"

# Wrapper compatible (mismo player embebido):
LD_LIBRARY_PATH="$PWD/build/bin" ./build/bin/nfsu2-player

# Si lo instalaste con scripts/lift_game.sh / install.sh:
~/.local/share/nfsu2-haldx/bin/nfsu2-player
```

`LD_LIBRARY_PATH` debe incluir `build/bin` para que el runtime encuentre
`libgraphics_cache.so`; sin él, el player usa la vía de audio en C++ puro
(correcta, pero más lenta). Sin `game_root`/`NFSU2_GAME_ROOT` ni
`--game-root`, el cartucho avisa y corre como stub.

### Juego original bajo Wine (oráculo de QA)

Para comparar comportamiento con el `SPEED2.EXE` original sin tocar tu prefijo
ni el `d3d9.dll` de ReShade de la carpeta del juego:

```bash
scripts/run_wine_original.sh
# opcional: DXVK_HUD=fps scripts/run_wine_original.sh
```

El script prepara un directorio temporal con symlinks a los datos del juego y
DXVK 3.1.1 x32 extraído del release local, y ejecuta Wine con
`WINEDLLOVERRIDES=d3d9=native`. Por defecto arranca el juego en español: crea
un prefijo staged con copia de los registros (sin tocar `~/.wine`) y fija
`Language = Spanish` en `HKLM\Software\Wow6432Node\EA Games\Need for Speed
Underground 2`. Muestra el contador de FPS de DXVK por defecto (`DXVK_HUD=fps`;
`DXVK_HUD=` lo desactiva), útil para comparar con la telemetría `perf fps=...`
del player nativo en `work/action.log`. Opciones útiles: `--language LANG`
(`NFSU2_WINE_LANGUAGE`), `--dry-run`, `--prefix DIR`, `--game-root DIR`,
`--no-dxvk` y `--help`.

### Harness funcional

`scripts/test_funcional.sh` arranca el player sin supervisión bajo Xvfb con una
línea de tiempo de teclas y emite un veredicto por escenario
(`tests/funcional/*.conf`). Los tipos de aserción están documentados en la
cabecera del script.

```bash
scripts/test_funcional.sh                             # todos los escenarios
scripts/test_funcional.sh tests/funcional/frontend.conf
```

Los reportes quedan en `work/funcional/<fecha>-<escenario>/` (`player.log`,
`action.log`, `report.txt`). Las acciones de pausa/mapa/mensajes en el mundo
libre (Escape/M/Tab) abren/cierran overlays nativos FEng (B14 parcial); la
navegación interna de scripts FEng y la validación manual de reapertura
siguen pendientes y todavía no tienen una aserción activa.

El nivel de log del runtime se controla con `log_level = warn` (o `debug`,
`info`, `error`, `quiet`) en `nfsu2-player.conf`; por defecto es `info`.

El diagnóstico/telemetría local (`work/action.log`, líneas `perf fps=...` y
`work/crash/`) está **desactivado por defecto**. No se envía nada fuera de la
máquina; para QA o depuración activalo con `telemetry = 1` en
`nfsu2-player.conf` (o `NFSU2_TELEMETRY=1`). El contador visual de FPS se
controla aparte con `DXVK_HUD=fps`. El harness funcional activa `telemetry = 1`
automáticamente en su configuración temporal.

El player de escritorio redirige el log de DXVK a
`$XDG_CACHE_HOME/nfsu2-haldx` o `~/.cache/nfsu2-haldx` (fallback
`/tmp/nfsu2-haldx`) salvo que `DXVK_LOG_PATH` esté definido; ya no deja
`nfsu2-player_d3d9.log` en el directorio de lanzamiento/raíz.

### Instalación

`scripts/install.sh --prefix <dir> --game-root <ruta> [--with-antimicrox]`
instala el cartucho, `haldx` y el player como un juego de escritorio
autosuficiente: el lanzador `bin/nfsu2-player` ejecuta `libexec/haldx` con el
`haldx.cartridge` instalado (o con `SPEED2.EXE` vía `HALDX_CARTRIDGE_PATH`).
El editor gráfico de remapeo es `./build/bin/nfsu2-input`.

## Contenido generado (no se commitea)

- `gen/` — C liftado desde `SPEED2.EXE` (27.742 funciones, ~9M líneas). Se
  produce con `pcrecomp` y es derivado del binario del juego. Con el runtime
  activo se compila dentro del cartucho y del player.
- `work/` — catálogo, semillas, EXE de análisis y logs del lift. También aloja
  lo que el build consume en local: `work/dxvk-native` (DXVK Native extraído)
  y, si existe, `work/rust-target/release/libgraphics_cache.so` (opcional: sin
  él el player usa el fallback de audio C++).
- `build/` — salida de CMake.

Los tres están en `.gitignore`. No hay assets, ejecutables ni código derivado
en el repositorio. `scripts/lift_game.sh` genera `gen/` desde la copia del
usuario; `scripts/prepare_gen.sh --copy <ruta-al-lift>` sirve para traer un
lift ya producido y `scripts/prepare_dxvk.sh <dxvk-native.tar.gz> [dest]`
extrae DXVK Native. La configuración del lift (`config/hooks.txt`,
`config/overrides.txt`, `config/exclude.txt`) y `lift.conf` están versionados:
no contienen código del juego, solo direcciones/parámetros de
interoperabilidad. Los parches de pcrecomp son genéricos y viven en
`../haldx/patches/pcrecomp/`.

## Estructura

```
src/cartridge.cpp   implementación del ABI de cartucho (común)
runtime/            runtime invitado/HLE portable + guest_profile.cpp
                    (GameProfile estándar de haldx para NFSU2); headers
                    compartidos como wrappers a ../haldx/runtime y
                    ../haldx/port; el puente D3D9 → DXVK y el host SDL3
                    genérico viven en ../haldx (haldx::d3d9, haldx::sdl3_host)
linux/              fuentes exclusivas Linux: player, input_mapper SDL3,
                    glue de política NFSU2 sobre haldx::sdl3_host, audio SDL3,
                    overrides de escritorio
android/            fuentes exclusivas Android aisladas (AAudio, JNI, DXVK
                    Android, overrides, hooks de plataforma); no se compilan
                    en el build Linux
config/             hooks/overrides/exclude del lift y configuración local
hooks/              parches por juego — futuro
gen/                C liftado (gitignored)
work/               artefactos del lift y dependencias locales (gitignored)
docs/               arquitectura, contrato, roadmap y planificación
scripts/            lift_game.sh (juego -> Linux; usa el driver de lift y los
                    parches de ../haldx), play.sh (lanzador local simple),
                    check.sh, qa_static.sh, test_funcional.sh,
                    prepare_gen.sh, prepare_dxvk.sh, install.sh
tests/              test DIK, input_mapping (ctest) y escenarios funcionales
```

## Estado siguiente

1. **Pausa/mapa/mensajes nativos (FEng) + paridad visual**: validar en QA
   manual el cierre limpio de pausa/help bar, la reapertura de SMS/mapa/pausa
   y la comparación visual contra el original Wine+DXVK;
   cerrar la navegación interna de submenús FEng. Es el frente activo (ver
   B14 y `docs/ROADMAP.md`).
2. **Separar el HLE**: mover memoria/PE/dispatch/kernel32/user32 genéricos a
   `haldx` y dejar en el cartucho solo los parches de NFSU2 (frontera
   `GameProfile`). Ver `docs/ARCHITECTURE.md`.
3. **Cerrar los huecos conocidos**: reflejos (B3) y entrada al garaje (B4).
4. **Cartucho sin bloquear**: `init` aún arranca el invitado de forma
   síncrona; el player ya lo hace en un hilo worker.
5. **Android/Windows**: backends de plataforma y builds por target.

Ver [docs/ROADMAP.md](docs/ROADMAP.md) y [docs/CARTRIDGE.md](docs/CARTRIDGE.md).

## Licencia

MIT para el código de este cartucho; ver [`LICENSE`](LICENSE) y
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) para dependencias externas,
contenido del juego y marcas. El C generado y los archivos del juego no se
distribuyen. Need for Speed es una marca de Electronic Arts; este proyecto no
está afiliado a EA.
