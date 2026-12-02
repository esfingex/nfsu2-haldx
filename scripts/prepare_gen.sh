#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Links (or replaces) gen/ with an existing lift output produced by pcrecomp.
set -euo pipefail

cd "$(dirname "$0")/.." || exit 1

if [[ ${1:-} == "" ]]; then
    echo "usage: scripts/prepare_gen.sh <path-to-gen-dir>" >&2
    echo "  e.g. scripts/prepare_gen.sh ../NFSU2-Revived-Android/src/recomp/gen" >&2
    exit 2
fi

source_dir="$(realpath "$1")"
if [[ ! -f "$source_dir/recomp_funcs.h" ]]; then
    echo "prepare_gen: $source_dir does not look like a lift output (missing recomp_funcs.h)" >&2
    exit 1
fi

rm -rf gen
ln -s "$source_dir" gen
echo "gen -> $source_dir"
find -L gen -maxdepth 1 -name 'recomp_*.c' | wc -l
