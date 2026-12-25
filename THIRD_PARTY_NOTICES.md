# Licencias y avisos de terceros

## Código de este repositorio

El código original de `nfsu2-haldx` se distribuye bajo la licencia **MIT**.
Ver [`LICENSE`](LICENSE). Los archivos fuente llevan
`SPDX-License-Identifier: MIT` y el gate `scripts/qa_static.sh` lo verifica.

## Contenido del juego

Este repositorio **no incluye** `SPEED2.EXE`, archivos de datos, texturas,
sonidos, videos ni el C liftado generado en `gen/`. Need for Speed
Underground 2 y sus marcas pertenecen a Electronic Arts; este proyecto no está
afiliado ni respaldado por EA. Cada usuario debe aportar su propia copia
legal del juego y el C generado localmente por `scripts/lift_game.sh` queda
fuera de esta licencia.

## Dependencias y herramientas externas

No se redistribuyen dentro del tarball fuente; se obtienen por separado y
conservan sus propias licencias:

| Proyecto | Uso | Licencia |
|---|---|---|
| [`haldx`](../haldx) | consola, ABI C y `haldx::port` (dependencia de build) | MIT |
| [`pcrecomp`](https://github.com/sp00nznet/pcrecomp) | lifter estático (los parches están en `../haldx/patches/pcrecomp/`) | MIT |
| `libgraphics_cache` (Rust) | kernels opcionales; el parche está en `patches/graphics_cache/` | según el proyecto de origen |
| SDL3 | ventana, input y audio del player Linux | zlib |
| DXVK Native | backend D3D9 → Vulkan (instalado aparte) | ver su distribución |
| `capstone` / `pefile` | herramientas Python del lift | BSD-3-Clause / MIT |

Los textos completos de las dependencias externas deben conservarse al
redistribuirlas por separado; este aviso no sustituye esas licencias.
