#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Convenience launcher for the locally built cartridge through haldx.
# Handles LD_LIBRARY_PATH, project lookup and the local nfsu2-player.conf.
set -euo pipefail

cd "$(dirname "$0")/.." || exit 1
repo_root=$PWD

haldx_prefix="${HALD_X_PREFIX:-../haldx-install}"
haldx_bin="${HALD_X_BIN:-}"
if [[ -z $haldx_bin ]]; then
    if [[ -x "$haldx_prefix/bin/haldx" ]]; then
        haldx_bin="$haldx_prefix/bin/haldx"
    elif [[ -x "../haldx/build/release/bin/haldx" ]]; then
        echo "play: warning: haldx is not installed at '$haldx_prefix'; using ../haldx/build/release/bin/haldx" >&2
        echo "      install it with: ../haldx/scripts/install.sh --prefix $haldx_prefix" >&2
        haldx_bin="../haldx/build/release/bin/haldx"
    else
        echo "play: haldx is not installed at '$haldx_prefix'; install it with:" >&2
        echo "      ../haldx/scripts/install.sh --prefix $haldx_prefix" >&2
        exit 1
    fi
fi

cartridge="build/bin/libnfsu2_cartridge.so"
[[ -f $cartridge ]] || {
    echo "play: cartridge not built at $cartridge" >&2
    echo "      run: cmake -S . -B build -DCMAKE_PREFIX_PATH=$haldx_prefix && cmake --build build --parallel 2" >&2
    exit 1
}

export NFSU2_MODS_DIR="${NFSU2_MODS_DIR:-$repo_root/mods}"
export LD_LIBRARY_PATH="$repo_root/build/bin:$repo_root/work/dxvk-native/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

if [[ $# -gt 0 && -f $1 ]]; then
    # Passing SPEED2.EXE directly: resolve the cartridge project by manifest executable.
    export HALDX_CARTRIDGE_PATH="$repo_root${HALDX_CARTRIDGE_PATH:+:$HALDX_CARTRIDGE_PATH}"
    exec "$haldx_bin" "$@"
fi

exec "$haldx_bin" --project "$repo_root" "$@"
