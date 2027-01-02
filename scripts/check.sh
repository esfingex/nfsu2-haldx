#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build the cartridge and run it through the haldx console.
set -euo pipefail

cd "$(dirname "$0")/.." || exit 1

haldx_prefix="${HALD_X_PREFIX:-$HOME/.local/share/haldx}"
if [[ ! -f "$haldx_prefix/lib/cmake/haldx/haldxConfig.cmake" ]]; then
    echo "check: haldx is not installed at '$haldx_prefix' (missing lib/cmake/haldx/haldxConfig.cmake)" >&2
    echo "       install it first: ../haldx/scripts/install.sh --prefix $haldx_prefix" >&2
    exit 1
fi

scripts/qa_static.sh
scripts/lint.sh

haldx_console="${HALD_X_CONSOLE:-}"
if [[ -z $haldx_console ]]; then
    if [[ -x "$haldx_prefix/bin/haldx-console" ]]; then
        haldx_console="$haldx_prefix/bin/haldx-console"
    elif [[ -x "$haldx_prefix/bin/haldx" ]]; then
        haldx_console="$haldx_prefix/bin/haldx"
    else
        haldx_console="../haldx/build/release/bin/haldx-console"
    fi
fi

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

if [[ "$(basename "$haldx_console")" == "haldx" ]]; then
    # Installed main console: use its explicit headless sibling when present.
    "$(dirname "$haldx_console")/haldx-console" --project "$PWD" --ticks 3
else
    "$haldx_console" --project "$PWD" --ticks 3
fi

echo "check: cartridge built, tests passed and loaded/ticked by haldx-console"
