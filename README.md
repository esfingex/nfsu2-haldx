# nfsu2-haldx

**Cartucho de Need for Speed: Underground 2 para la consola [haldx](../haldx).**

Este repositorio **no es la consola**: es el cartucho del juego. Contiene el C
liftado desde `SPEED2.EXE`, el `GameProfile` de NFSU2, el runtime del invitado y
los hooks/parches propios del juego. haldx aporta el ABI C, el cargador de
cartuchos, el HLE genérico, la plataforma D3D9 → DXVK, el host SDL3 y las
herramientas de lift.

> Estado: el juego arranca, muestra intros, menús, mundo libre y carrera con el
> player Linux (SDL3 + DXVK Native). Sin `gen/` o sin runtime, el cartucho
> compila como stub. Queda QA manual fina de overlays FEng (pausa/mapa/SMS),
> submenús, paridad visual contra el original, reflejos y entrada al garaje.

## Requisitos

- `haldx` compilado e instalado en un prefijo (por ejemplo `../haldx-install`).
- Una copia legal del juego en una carpeta propia (no se incluye aquí).
- CMake ≥ 3.22 y clang (un build con GCC congela las intros).
- `pcrecomp` en commit `35548b8`; los parches están en
  `../haldx/patches/pcrecomp/` y `scripts/lift_game.sh` los aplica solo si
  partes de un checkout limpio (también sirve uno ya parcheado).
- Python 3 con `capstone` y `pefile`.
- SDL3 de desarrollo (`pkg-config sdl3`) y DXVK Native
  (`dxvk-native-3.1.1-steamrt-sniper.tar.gz`).
- Xvfb solo para el harness funcional.

## Compilar

```bash
# 1. Instalar haldx con DXVK (una vez)
cmake -S ../haldx -B ../haldx/build/release \
  -DCMAKE_BUILD_TYPE=Release \
  -DHALD_X_DXVK_INCLUDE_DIR="$PWD/work/dxvk-native/usr/include/dxvk"
cmake --build ../haldx/build/release --parallel
cmake --install ../haldx/build/release --prefix ../haldx-install

# 2. Compilar cartucho, player y editor de input
cmake -S . -B build -DCMAKE_PREFIX_PATH=../haldx-install \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DNFSU2_PCRECOMP=/ruta/a/pcrecomp
cmake --build build --parallel 2

# 3. Gates: análisis estático, build, ctest y carga headless del cartucho
scripts/check.sh
```

`NFSU2_WITH_RUNTIME` se activa si existen `gen/recomp_funcs.h` y
`$NFSU2_PCRECOMP/runtime/recomp32/recomp_types.h`. Si faltan, el cartucho se
compila como stub.

## Lift desde tu copia del juego

Con el juego v1.3 (`SPEED2.EXE` SHA-256
`f9dd86c054878ce6276beb07c1fd61874f7a1e4bf1f241b084c65b73e24168a7`), un solo
script hace todo el camino (normalizar, escanear seeds, catalogar, lift a
`gen/`, compilar e instalar):

```bash
scripts/lift_game.sh \
  --game-root "/ruta/Need for Speed Underground 2" \
  --dxvk-tarball /ruta/dxvk-native-3.1.1-steamrt-sniper.tar.gz \
  --haldx-prefix ../haldx-install
```

Opciones útiles: `--check-only`, `--reuse-catalog`, `--no-build`,
`--no-install`, `--force`, `--jobs N` y `--run`.

`gen/`, `work/` y `build/` son locales y están ignorados por git. El C liftado
deriva del ejecutable del juego y nunca se sube al repositorio. Tampoco se
incluyen assets ni `SPEED2.EXE`.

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
disponible. Para el host headless de contrato:

```bash
../haldx-install/bin/haldx-console --project . --ticks 3 \
  --game-root "/ruta/Need for Speed Underground 2"
```

### Instalación como juego de escritorio

```bash
scripts/install.sh --prefix ~/.local/share/nfsu2-haldx \
  --game-root "/ruta/Need for Speed Underground 2"
```

Instala `haldx`, el cartucho, el manifiesto, el player de compatibilidad y el
lanzador `bin/nfsu2-player`. El editor gráfico de remapeo es
`./build/bin/nfsu2-input`.

### Juego original bajo Wine (oráculo de QA)

```bash
scripts/run_wine_original.sh
```

Prepara un prefijo temporal con symlinks a los datos del juego y DXVK 3.1.1
x32, ejecuta Wine con `d3d9=native` y muestra los FPS de DXVK. No modifica
`~/.wine`.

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
config/             hooks/overrides/exclude del lift y configuración
gen/                C liftado (gitignored)
work/               artefactos del lift y dependencias locales (gitignored)
docs/               arquitectura, contrato, roadmap y release
scripts/            lift_game.sh, play.sh, check.sh, qa_static.sh, install.sh…
tests/              tests CTest y escenarios funcionales
```

## Próximos pasos

1. QA manual de cierre/reapertura de pausa, mapa y SMS, y de submenús FEng.
2. Paridad visual contra el original Wine+DXVK.
3. Verificar reflejos y entrada al garaje.
4. Backends Android/Windows.

Ver [docs/ROADMAP.md](docs/ROADMAP.md) y [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Licencia

MIT para el código de este repositorio. Ver [`LICENSE`](LICENSE) y
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md). El C generado y los archivos
del juego no se distribuyen. Need for Speed es una marca de Electronic Arts;
este proyecto no está afiliado a EA.
