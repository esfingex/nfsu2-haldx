#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Prepares gen/ from an existing lift output produced by pcrecomp.
#
#   scripts/prepare_gen.sh [--copy|--link] <path-to-gen-dir>
#
# --link (default): gen/ becomes a symlink to the given lift directory.
#   Zero disk cost, single source of truth — but every edit in gen/ also
#   lands in the source tree and vice versa. This is how the Android
#   project used to borrow this repo's lift before the lift tools moved.
# --copy: gen/ becomes a real, byte-identical copy (mtimes preserved, so
#   incremental builds survive the swap). Edits in either tree stop
#   leaking to the other. Verified: recomp_*.c count, sha256 of
#   recomp_funcs.h / lift_stats.json, inode divergence.
set -euo pipefail

cd "$(dirname "$0")/.." || exit 1

mode=--link
case ${1:-} in
    --copy|--link) mode="$1"; shift ;;
esac

if [[ ${1:-} == "" ]]; then
    echo "usage: scripts/prepare_gen.sh [--copy|--link] <path-to-gen-dir>" >&2
    echo "  --link  gen/ becomes a symlink (default; edits leak both ways)" >&2
    echo "  --copy  gen/ becomes a byte-identical copy (mtimes kept; isolated)" >&2
    echo "  e.g. scripts/prepare_gen.sh --copy ../NFSU2-Revived-Android/src/recomp/gen" >&2
    exit 2
fi

source_dir="$(realpath "$1")"
if [[ ! -f "$source_dir/recomp_funcs.h" ]]; then
    echo "prepare_gen: $source_dir does not look like a lift output (missing recomp_funcs.h)" >&2
    exit 1
fi

count_sources() {
    find "$1" -maxdepth 1 -name 'recomp_*.c' | wc -l
}

rm -rf gen
case "$mode" in
    --link)
        ln -s "$source_dir" gen
        echo "gen -> $source_dir (symlink)"
        echo "recomp_*.c: $(count_sources gen)"
        ;;
    --copy)
        mkdir gen
        cp -a "$source_dir/." gen/
        n_src="$(count_sources "$source_dir")"
        n_dst="$(count_sources gen)"
        if [[ "$n_src" != "$n_dst" ]]; then
            echo "prepare_gen: copy FAILED: $n_src sources in $source_dir vs $n_dst in gen/" >&2
            exit 1
        fi
        for f in recomp_funcs.h lift_stats.json; do
            if [[ -f "$source_dir/$f" ]]; then
                s_src="$(sha256sum "$source_dir/$f" | cut -d' ' -f1)"
                s_dst="$(sha256sum "gen/$f" | cut -d' ' -f1)"
                if [[ "$s_src" != "$s_dst" ]]; then
                    echo "prepare_gen: copy FAILED: sha256 mismatch on $f" >&2
                    exit 1
                fi
            fi
        done
        i_src="$(stat -c %i "$source_dir/recomp_0000.c" 2>/dev/null || echo n/a)"
        i_dst="$(stat -c %i gen/recomp_0000.c 2>/dev/null || echo n/a)"
        if [[ "$i_src" == "$i_dst" && "$i_src" != "n/a" ]]; then
            echo "prepare_gen: WARNING: same inode in both paths (not an independent copy?)" >&2
        fi
        echo "gen <- $source_dir (byte-identical copy, $n_dst recomp_*.c)"
        echo "inode recomp_0000.c: source=$i_src copy=$i_dst"
        ;;
esac
