#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Extracts the dxvk-native steamrt-sniper package into work/dxvk-native.
set -euo pipefail

cd "$(dirname "$0")/.." || exit 1

tar_path="${1:-/home/esfingex/Games/NFSU2/NFSU2-Revived-Android/ports/releases/dxvk-native-3.1.1-steamrt-sniper.tar.gz}"
if [[ ! -f "$tar_path" ]]; then
    echo "prepare_dxvk: package not found: $tar_path" >&2
    exit 1
fi

rm -rf work/dxvk-native
mkdir -p work/dxvk-native
tar -xzf "$tar_path" -C work/dxvk-native

echo "prepare_dxvk: extracted $tar_path"
ls -lh work/dxvk-native/usr/lib/libdxvk_d3d9.so
