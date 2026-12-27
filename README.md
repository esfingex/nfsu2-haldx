# nfsu2-haldx

**Cartucho de Need for Speed: Underground 2 para la consola [haldx](../haldx).**

Este repositorio **no es la consola**: es el cartucho del juego. Contiene el
`GameProfile` de NFSU2, el runtime del invitado y los hooks/parches propios del
juego. haldx aporta el ABI C, el cargador de cartuchos, el HLE genérico, la
plataforma D3D9 → DXVK y el host SDL3.

> Estado: el juego arranca, muestra intros, menús, mundo libre y carrera con el
> player Linux (SDL3 + DXVK Native). Sin los artefactos locales de ejecución,
> el cartucho compila como stub. Queda QA manual fina de overlays FEng
> (pausa/mapa/SMS), submenús, paridad visual con la versión original, reflejos
> y entrada al garaje.

## Requisitos

- `haldx` compilado e instalado en un prefijo (por ejemplo `../haldx-install`).
- Una copia legal del juego en una carpeta propia (no se incluye aquí).
- CMake ≥ 3.22 y clang (un build con GCC congela las intros).
- SDL3 de desarrollo (`pkg-config sdl3`) y DXVK Native
  (`dxvk-native-3.1.1-steamrt-sniper.tar.gz`).
- Xvfb solo para el harness funcional.

Los artefactos locales de ejecución no se distribuyen con el repositorio y
quedan fuera de git.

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
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build --parallel 2

# 3. Gates: análisis estático, build, ctest y carga headless del cartucho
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
