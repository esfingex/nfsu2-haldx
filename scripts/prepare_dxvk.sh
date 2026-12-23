#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Extracts the dxvk-native steamrt-sniper package into work/dxvk-native.
set -euo pipefail

cd "$(dirname "$0")/.." || exit 1

tar_path="${1:-${NFSU2_DXVK_TARBALL:-work/dxvk-native-3.1.1-steamrt-sniper.tar.gz}}"
dest="${2:-${NFSU2_DXVK_ROOT:-work/dxvk-native}}"
if [[ ! -f "$tar_path" ]]; then
    echo "prepare_dxvk: package not found: $tar_path" >&2
    echo "usage: scripts/prepare_dxvk.sh <dxvk-native-3.1.1-steamrt-sniper.tar.gz> [dest]" >&2
    exit 1
fi

rm -rf "$dest"
mkdir -p "$dest"
tar -xzf "$tar_path" -C "$dest"

echo "prepare_dxvk: extracted $tar_path -> $dest"
ls -lh "$dest/usr/lib/libdxvk_d3d9.so"
