# Runtime

Portable guest runtime and Win32 HLE imported from the NFSU2 Revived
reference implementation (MIT) and adapted to build headless on Linux.

- `guest_runtime.cpp` owns the guest memory, PE load, dispatch, HLE and the
  NFSU2 boot sequence.
- `*.inc` are the HLE modules included into that translation unit.
- `linux/` has the headless stubs and the non-Android `<android/log.h>` shim.

The lifted C itself lives in `../gen/` (gitignored). This directory is the
runtime source that will be split into a generic `haldx` runtime and an
NFSU2-specific profile in the HLE-separation milestone.
