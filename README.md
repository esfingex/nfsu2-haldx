# nfsu2-haldx

**Cartucho de Need for Speed: Underground 2 para la consola [haldx](../haldx).**

Este proyecto **no es la consola**. Es el cartucho: el pegamento específico del
juego, los hooks y el C liftado desde `SPEED2.EXE`. `haldx` aporta el runtime,
el HLE, los gráficos, el audio y el input.

> Estado: **v0.2 vertical slice**. El cartucho compila el runtime portable y el
> C liftado, arranca el juego real y llega hasta el primer servicio no
> implementado (`Direct3DCreate9`). Sin `gen/` o sin runtime sigue funcionando
> como stub.

## Requisitos

- `haldx` compilado e instalado (o un prefijo de instalación).
- Los archivos del juego en una carpeta propia (no se incluyen aquí).
- CMake ≥ 3.22 y un compilador C++20.

## Build

```bash
# 1. Instala la consola una vez
cmake --install ../haldx/build/release --prefix ../haldx-install

# 2. Compila el cartucho
cmake -S . -B build -DCMAKE_PREFIX_PATH=../haldx-install \
  -DNFSU2_PCRECOMP=/path/to/pcrecomp
cmake --build build
```

`NFSU2_WITH_RUNTIME` se activa solo si existen `gen/recomp_funcs.h` y
`$NFSU2_PCRECOMP/runtime/recomp32/recomp_types.h`. Si no existen, compila el
stub sin runtime.

## Ejecutar el vertical slice

```bash
export NFSU2_GAME_ROOT="/home/esfingex/.wine/drive_c/Program Files (x86)/Need for Speed Underground 2"
../haldx/build/release/bin/haldx-console \
  --cartridge build/bin/libnfsu2_cartridge.so \
  --ticks 3
```

Con el runtime activo, ejecuta el CRT real, crea hilos invitados, hace HLE de
registro/ficheros y se detiene en:

```
HLE pending: d3d9.dll!Direct3DCreate9 from 0x0063bd30
```

Sin `NFSU2_GAME_ROOT`, el cartucho lo avisa y corre como stub.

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
runtime/            runtime portable + HLE (importado de NFSU2 Revived)
config/             configuración local (rutas, offsets) — futuro
hooks/              parches por juego — futuro
gen/                C liftado (gitignored)
work/               artefactos del lift (gitignored)
docs/               arquitectura, contrato y roadmap
scripts/            prepare_gen.sh, check.sh
```

## Estado siguiente

1. **Separar el HLE**: mover memoria/PE/dispatch/kernel32/user32 genéricos a
   `haldx` y dejar en el cartucho solo los parches de NFSU2.
2. Implementar `Direct3DCreate9` (stub o DXVK) para pasar el siguiente límite.
3. Loop interactivo: `init` no debe bloquear; el runtime va en worker.
4. Android/Windows: backends de plataforma y builds por target.

Ver [docs/ROADMAP.md](docs/ROADMAP.md) y [docs/CARTRIDGE.md](docs/CARTRIDGE.md).

## Licencia

MIT para el código de este cartucho. El C generado y los archivos del juego no
se distribuyen. Need for Speed es una marca de Electronic Arts; este proyecto
no está afiliado a EA.
