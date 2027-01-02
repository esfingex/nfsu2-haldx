#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Corre NFSU2 ya preparado: usa el build local o, si no existe, la instalación
# de escritorio (~/.local/share/nfsu2-haldx).
set -euo pipefail

cd "$(dirname "$0")/.." || exit 1
repo_root=$PWD

installed_prefix="${NFSU2_INSTALL_PREFIX:-$HOME/.local/share/nfsu2-haldx}"
installed_player="$installed_prefix/bin/nfsu2-player"

cartridge="build/bin/libnfsu2_cartridge.so"
if [[ -f $cartridge ]]; then
    haldx_prefix="${HALD_X_PREFIX:-$HOME/.local/share/haldx}"
    haldx_bin="${HALD_X_BIN:-}"
    if [[ -z $haldx_bin ]]; then
        if [[ -x "$haldx_prefix/bin/haldx" ]]; then
            haldx_bin="$haldx_prefix/bin/haldx"
        elif [[ -x "../haldx/build/release/bin/haldx" ]]; then
            echo "play: warning: haldx is not installed at '$haldx_prefix'; using ../haldx/build/release/bin/haldx" >&2
            echo "      install it with: ../haldx/scripts/prepare.sh" >&2
            haldx_bin="../haldx/build/release/bin/haldx"
        else
            echo "play: haldx is not installed at '$haldx_prefix'; prepare it with:" >&2
            echo "      ../haldx/scripts/prepare.sh --prefix $haldx_prefix" >&2
            exit 1
        fi
    fi

    export NFSU2_MODS_DIR="${NFSU2_MODS_DIR:-$repo_root/mods}"
    export LD_LIBRARY_PATH="$repo_root/build/bin:$repo_root/work/dxvk-native/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

    if [[ $# -gt 0 && -f $1 ]]; then
        # Passing SPEED2.EXE directly: resolve the cartridge project by manifest executable.
        export HALDX_CARTRIDGE_PATH="$repo_root${HALDX_CARTRIDGE_PATH:+:$HALDX_CARTRIDGE_PATH}"
        exec "$haldx_bin" "$@"
    fi
    exec "$haldx_bin" --project "$repo_root" "$@"
fi

if [[ -x $installed_player ]]; then
    exec "$installed_player" "$@"
fi

echo "play: NFSU2 todavía no está preparado." >&2
echo "      Ejecutá primero:" >&2
echo "      ./scripts/prepare.sh --game-root \"/ruta/Need for Speed Underground 2\" \\" >&2
echo "          --dxvk-tarball /ruta/dxvk-native-3.1.1-steamrt-sniper.tar.gz" >&2
exit 1
