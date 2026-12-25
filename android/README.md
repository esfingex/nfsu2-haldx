# Fuentes Android

Esta carpeta contiene la mitad Android del port, aislada del build Linux y del
núcleo portable `runtime/`:

- `platform/guest_*_platform.inc`: fragmentos HLE incluidos por el runtime
  compartido a través del directorio de plataforma.
- `platform/runtime_log_platform.h`: adaptador Android de logs.
- `platform/d3d9_platform.cpp`: hooks D3D9 de Android (ANativeWindow, contraste,
  tuner DXVK y MSAA móvil).
- `platform/overrides_android.c`: override Android para `0x005C68D0`
  (aproximación de gamma para GPUs TBDR).
- `platform/platform_headers.h`: cabeceras NDK usadas por los fragmentos.

El build CMake actual solo cablea `NFSU2_PLATFORM=linux`. Cuando se retome
Android, se debe seleccionar esta carpeta, definir `NFS_D3D9_BACKEND`, adaptar
los includes de D3D9 a las cabeceras de `haldx/player/` y reutilizar
`runtime/input_mapping.{h,cpp}` para el mapeo de entrada.
