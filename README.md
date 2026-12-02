# nfsu2-haldx

**Cartucho de Need for Speed: Underground 2 para la consola [haldx](../haldx).**

Este proyecto **no es la consola**. Es el cartucho: el pegamento específico del
juego, los hooks y el C liftado desde `SPEED2.EXE`. `haldx` aporta el runtime,
el HLE, los gráficos, el audio y el input.

> Estado: **v0.1 scaffold**. El cartucho carga en `haldx-console`, valida
> `NFSU2_GAME_ROOT` y ejecuta ticks como stub. Todavía no ejecuta el juego
> porque `haldx` no tiene runtime invitado/HLE.

## Requisitos

- `haldx` compilado e instalado (o un prefijo de instalación).
- Los archivos del juego en una carpeta propia (no se incluyen aquí).
- CMake ≥ 3.22 y un compilador C++20.

## Build

```bash
# 1. Instala la consola una vez
cmake --install ../haldx/build/release --prefix ../haldx-install

# 2. Compila el cartucho
cmake -S . -B build -DCMAKE_PREFIX_PATH=../haldx-install
cmake --build build
```

## Ejecutar el stub

```bash
export NFSU2_GAME_ROOT="/home/esfingex/.wine/drive_c/Program Files (x86)/Need for Speed Underground 2"
../haldx/build/release/bin/haldx-console \
  --cartridge build/bin/libnfsu2_cartridge.so \
  --ticks 3
```

Si `NFSU2_GAME_ROOT` no está definido, el cartucho lo avisa y corre igual como
stub. Si está definido, comprueba que exista `SPEED2.EXE`.

## Contenido generado (no se commitea)

- `gen/` — C liftado desde `SPEED2.EXE` (27.742 funciones, ~9M líneas). Se
  produce con `pcrecomp` y es derivado del binario del juego.
- `work/` — catálogo, semillas, EXE de análisis y logs del lift.
- `build/` — salida de CMake.

Los tres están en `.gitignore`. No hay assets, ejecutables ni código derivado
en el repositorio.

## Estructura

```
src/cartridge.cpp   implementación del ABI de cartucho
config/             configuración local (rutas, offsets) — futuro
hooks/              parches por juego — futuro
gen/                C liftado (gitignored)
work/               artefactos del lift (gitignored)
docs/               arquitectura, contrato y roadmap
scripts/            prepare_gen.sh, check.sh
```

## Estado siguiente

1. `haldx` necesita el runtime invitado + HLE (v0.2–v0.4).
2. Cuando exista, `gen/` se compila dentro del cartucho y `tick` llama al
   entry point del juego.
3. Después: DXVK, audio, input y los hooks de NFSU2.

Ver [docs/ROADMAP.md](docs/ROADMAP.md) y [docs/CARTRIDGE.md](docs/CARTRIDGE.md).

## Licencia

MIT para el código de este cartucho. El C generado y los archivos del juego no
se distribuyen. Need for Speed es una marca de Electronic Arts; este proyecto
no está afiliado a EA.
