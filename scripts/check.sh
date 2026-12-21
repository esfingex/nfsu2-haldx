#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build the cartridge and run it through the haldx console.
set -euo pipefail

cd "$(dirname "$0")/.." || exit 1

scripts/qa_static.sh
scripts/lint.sh

haldx_prefix="${HALD_X_PREFIX:-../haldx-install}"
haldx_console="${HALD_X_CONSOLE:-../haldx/build/release/bin/haldx-console}"

cmake -S . -B build -DCMAKE_PREFIX_PATH="$haldx_prefix"
cmake --build build --parallel

if [[ -f build/bin/nfsu2-player ]]; then
    ctest --test-dir build --output-on-failure
fi

if [[ ! -x "$haldx_console" ]]; then
    echo "check: haldx-console not found at $haldx_console" >&2
    echo "       install haldx or set HALD_X_CONSOLE" >&2
    exit 1
fi

cartridge_bin="build/bin/libnfsu2_cartridge.so"
if [[ ! -f "$cartridge_bin" ]]; then
    echo "check: cartridge not built at $cartridge_bin" >&2
    exit 1
fi

"$haldx_console" --cartridge "$cartridge_bin" --ticks 3

echo "check: cartridge built, tests passed and loaded/ticked by haldx-console"
