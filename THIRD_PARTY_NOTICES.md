# Licencias y avisos de terceros

## Código de este repositorio

El código original de `nfsu2-haldx` se distribuye bajo la licencia **MIT**.
Ver [`LICENSE`](LICENSE). Los archivos fuente llevan
`SPDX-License-Identifier: MIT` y el gate `scripts/qa_static.sh` lo verifica.

## Contenido del juego

Este repositorio **no incluye** `SPEED2.EXE`, archivos de datos, texturas,
sonidos, videos ni artefactos locales de ejecución. Need for Speed Underground
2 y sus marcas pertenecen a Electronic Arts; este proyecto no está afiliado ni
respaldado por EA. Cada usuario debe aportar su propia copia legal del juego.

## Dependencias y herramientas externas

No se redistribuyen dentro del tarball fuente; se obtienen por separado y
conservan sus propias licencias:

| Proyecto | Uso | Licencia |
|---|---|---|
| [`haldx`](../haldx) | consola, ABI C y `haldx::port` (dependencia de build) | MIT |
| `libgraphics_cache` (Rust) | kernels opcionales; el parche está en `patches/graphics_cache/` | según el proyecto de origen |
| SDL3 | ventana, input y audio del player Linux | zlib |
| DXVK Native | backend D3D9 → Vulkan (instalado aparte) | ver su distribución |
| `libFLAC` | decodificación sin pérdida del mod de música propia | BSD-3-Clause |
| `libmpg123` | decodificación del formato EALayer3 original para el fallback de temas faltantes | LGPL-2.1 |

Las dependencias de las herramientas de build de `haldx` se documentan en el
repositorio de `haldx`. Los textos completos de las dependencias externas deben
conservarse al redistribuirlas por separado; este aviso no sustituye esas
licencias.

## Código adaptado con atribución

El enganche de música nativa con EA Trax (`runtime/ea_trax_hook.c`) adapta
direcciones de memoria, descubrimiento de readers y lógica de sustitución de
`runtime/radio.c` del proyecto [`th0mk/nfsu2-web`](https://github.com/th0mk/nfsu2-web),
distribuido bajo licencia MIT:

```text
MIT License

Copyright (c) 2026 th0mk

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Mods externos opcionales

- **Need for Speed Underground 2 Redux HD Textures** («ReduxHD»), de
  **Awesome Mods** (`epicawesomemods`): paquete de texturas HD opcional que el
  usuario descarga por separado desde
  <https://www.nexusmods.com/needforspeedunderground2/mods/13>. No se
  redistribuye en este repositorio ni en el tarball de release; se instala como
  mod local en `mods/` respetando las condiciones de su autor.
