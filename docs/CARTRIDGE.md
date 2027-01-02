# Contrato del cartucho

El cartucho exporta la entrada C obligatoria:

```c
HALDX_CARTRIDGE_API const haldx_cartridge_desc* haldx_cartridge_get_desc(void);
```

Y, si tiene ventana y event loop propio, la entrada interactiva opcional:

```c
HALDX_CARTRIDGE_API int haldx_cartridge_run(haldx_ctx* ctx);
```

## Descriptor

```c
typedef struct haldx_cartridge_desc {
    uint32_t struct_size;
    const char* id;       /* "nfsu2" */
    const char* name;     /* "Need for Speed: Underground 2" */
    const char* version;
    void* user;
    haldx_status (*init)(void* user, haldx_ctx* ctx);
    haldx_status (*tick)(void* user, haldx_ctx* ctx, double dt_seconds);
    void (*shutdown)(void* user, haldx_ctx* ctx);
} haldx_cartridge_desc;
```

## Estado actual

El mismo descriptor sirve para dos builds:

- **Con runtime** (cuando los artefactos locales de ejecución están
  disponibles): `init` valida el `game_root`, busca `SPEED2.EXE` y arranca
  `connectGuestRuntime()` (memoria invitada, mapa PE, imports al HLE,
  ejecución del entry point). `tick` registra el estado cada 60 ticks y
  `shutdown` pide detener el runtime.
- **Stub** (sin artefactos locales de ejecución): `init` solo valida el
  `game_root` y avisa; `tick` y `shutdown` registran actividad.

`haldx-console` usa siempre el ciclo headless: corre el CRT, los hilos del
invitado y el HLE de archivos/registro, y se detiene en el límite D3D9. El
camino gráfico lo da `haldx` mediante `haldx_cartridge_run`, que ejecuta el
player SDL3 + DXVK; `nfsu2-player` es un wrapper compatible del mismo player.

## Game root

Los archivos del juego los aporta el usuario y nunca se copian al repo:

```bash
export NFSU2_GAME_ROOT="/ruta/Need for Speed Underground 2"
```

La carpeta debe contener `SPEED2.EXE` y los datos del juego (`GLOBAL/`,
`CARS/`, `TRACKS/`, `SOUND/`, `MOVIES/`, `SDATA/`, etc.).

## Artefactos locales

Los artefactos de ejecución preparados localmente se compilan dentro del
cartucho (`nfsu2_guest`) y del player cuando el runtime está activo. Quedan
solo en el entorno local y no se versionan.

## Compilación e instalación

El camino recomendado es un solo comando:

```bash
scripts/prepare.sh \
  --game-root "/ruta/Need for Speed Underground 2" \
  --dxvk-tarball ~/Descargas/dxvk-native-3.1.1-steamrt-sniper.tar.gz
```

El script muestra el plan y pide confirmación, instala las dependencias del
sistema según la distribución, compila e instala `haldx`, extrae DXVK Native
en `work/dxvk-native`, ejecuta `scripts/lift_game.sh` (si falta `gen/`) y deja
el juego instalado con `scripts/install.sh`. Ver el detalle y las opciones en
el [`README.md`](../README.md#1-preparar-el-juego-una-vez). `work/` y `gen/`
son locales y regenerables; no se versionan.

Para recompilar cambios de código o correr los gates con los artefactos ya
preparados:

```bash
scripts/prepare.sh --skip-deps --skip-haldx --skip-lift
scripts/check.sh
```

## Manifiesto

El proyecto incluye `haldx.cartridge`:

```ini
id = nfsu2
name = Need for Speed: Underground 2
version = 0.1.0
executable = SPEED2.EXE
library = build/bin/libnfsu2_cartridge.so
```

`haldx <ruta>` acepta el directorio del proyecto, el manifiesto, la biblioteca o
un `SPEED2.EXE`. Si recibe el ejecutable, lo busca por `executable` en
`HALDX_CARTRIDGE_PATH`/`HALDX_CARTRIDGE`/directorio actual y usa su carpeta como
`game_root`. Ver el contrato completo en `../haldx/docs/CARTRIDGE.md`.
