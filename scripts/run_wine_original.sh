#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Launch the original Windows SPEED2.EXE under Wine using DXVK for the
# original-game QA oracle (not the native nfsu2-haldx player).
#
# It stages a symlink directory outside the repository and swaps only the
# D3D9 DLLs for DXVK, so the real game folder and its ReShade files stay intact.
set -euo pipefail

ROOT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
PREFIX=${WINEPREFIX:-"$HOME/.wine"}
GAME_ROOT=${NFSU2_WINE_GAME_ROOT:-}
USE_DXVK=1
DRY_RUN=0
WINE_BIN=${WINE:-wine}
LANGUAGE=${NFSU2_WINE_LANGUAGE:-Spanish}
DXVK_ARCH=${NFSU2_DXVK_ARCH:-x32}
DXVK_TARBALL=${NFSU2_DXVK_TARBALL:-"$HOME/Games/NFSU2/NFSU2-Revived-Android/ports/releases/dxvk-3.1.1.tar.gz"}
DXVK_SRC_DIR=${NFSU2_DXVK_SRC_DIR:-}
CACHE_ROOT=${XDG_CACHE_HOME:-"$HOME/.cache"}/nfsu2-haldx

usage() {
    cat <<'EOF'
Usage: scripts/run_wine_original.sh [options]

Launch the original Need for Speed Underground 2 (SPEED2.EXE) under Wine with
DXVK, using the game files from the configured Wine prefix. By default the
script reads game_root from nfsu2-player.conf if it still exists, otherwise
uses $WINEPREFIX/drive_c/Program Files (x86)/Need for Speed Underground 2.

Options:
  --game-root DIR   Game directory containing SPEED2.EXE
  --prefix DIR      Wine prefix (default: $WINEPREFIX or ~/.wine)
  --no-dxvk         Run plain Wine without the DXVK staging directory
  --language LANG   Game language stored in the Wine registry (default: Spanish)
  --dry-run         Prepare the staging directory and print the command only
  -h, --help        Show this help

Environment:
  WINE                       Wine executable (default: wine)
  NFSU2_WINE_LANGUAGE        Same as --language (default: Spanish)
  NFSU2_WINE_GAME_ROOT       Same as --game-root
  NFSU2_DXVK_TARBALL         DXVK release archive containing x32/x64 d3d9.dll
  NFSU2_DXVK_SRC_DIR         Directory with extracted d3d9.dll (+ optional dxgi.dll)
  NFSU2_DXVK_ARCH            x32 (default) or x64
  DXVK_HUD                   DXVK HUD (default: fps; set empty to disable)

The DXVK log is written to the staging directory unless DXVK_LOG_PATH is set.
EOF
}

while (($# > 0)); do
    case "$1" in
        --game-root)
            [[ $# -ge 2 ]] || { echo "error: --game-root requires a directory" >&2; exit 2; }
            GAME_ROOT=$2
            shift 2
            ;;
        --prefix)
            [[ $# -ge 2 ]] || { echo "error: --prefix requires a directory" >&2; exit 2; }
            PREFIX=$2
            shift 2
            ;;
        --no-dxvk)
            USE_DXVK=0
            shift
            ;;
        --language)
            [[ $# -ge 2 ]] || { echo "error: --language requires a value" >&2; exit 2; }
            LANGUAGE=$2
            shift 2
            ;;
        --dry-run)
            DRY_RUN=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "error: unknown option: $1" >&2
            usage >&2
            exit 2
            ;;
    esac
done

if [[ -z $GAME_ROOT && -f "$ROOT_DIR/nfsu2-player.conf" ]]; then
    conf_root=$(sed -n 's/^game_root[[:space:]]*=[[:space:]]*//p' "$ROOT_DIR/nfsu2-player.conf" | head -1)
    if [[ -n $conf_root && -f "$conf_root/SPEED2.EXE" ]]; then
        GAME_ROOT=$conf_root
    fi
fi
if [[ -z $GAME_ROOT ]]; then
    GAME_ROOT="$PREFIX/drive_c/Program Files (x86)/Need for Speed Underground 2"
fi
if [[ ! -f "$GAME_ROOT/SPEED2.EXE" ]]; then
    echo "error: SPEED2.EXE not found in: $GAME_ROOT" >&2
    echo "       pass --game-root DIR or set NFSU2_WINE_GAME_ROOT" >&2
    exit 1
fi
if [[ ! -d $PREFIX ]]; then
    echo "error: Wine prefix not found: $PREFIX" >&2
    exit 1
fi

# Do not touch the user's real Wine prefix registry: stage a private prefix
# view in the cache with copied registry hives and symlinked drive_c/dosdevices.
# The original game reads its UI language from the 32-bit HKLM view (value
# "Language" under EA Games\Need for Speed Underground 2); set it on the
# staged prefix so the Wine oracle runs in Spanish like the native player.
STAGE_PREFIX="$CACHE_ROOT/wine-orig-prefix"
prepare_stage_prefix() {
    rm -rf "$STAGE_PREFIX"
    mkdir -p "$STAGE_PREFIX"
    local entry name
    for entry in "$PREFIX"/* "$PREFIX"/.[!.]*; do
        [[ -e $entry || -L $entry ]] || continue
        name=$(basename "$entry")
        case "$name" in
            system.reg|user.reg|userdef.reg|.update-timestamp|dosdevices)
                cp -a "$entry" "$STAGE_PREFIX/$name"
                ;;
            *)
                ln -s "$entry" "$STAGE_PREFIX/$name"
                ;;
        esac
    done
}

configure_wine_language() {
    local reg_key='HKLM\Software\Wow6432Node\EA Games\Need for Speed Underground 2'
    if ((DRY_RUN)); then
        printf 'WINEPREFIX=%q WINEDEBUG=-all %q reg add %q /v Language /t REG_SZ /d %q /f\n' \
            "$STAGE_PREFIX" "$WINE_BIN" "$reg_key" "$LANGUAGE"
        return 0
    fi
    if env WINEPREFIX="$STAGE_PREFIX" WINEDEBUG=-all "$WINE_BIN" reg add "$reg_key" \
        /v Language /t REG_SZ /d "$LANGUAGE" /f >/dev/null 2>&1; then
        echo "run_wine_original: language=$LANGUAGE" >&2
    else
        echo "run_wine_original: warning: could not set game language '$LANGUAGE' in staged prefix" >&2
    fi
}

prepare_stage_prefix
configure_wine_language

if ((USE_DXVK == 0)); then
    cmd=("$WINE_BIN" "SPEED2.EXE")
    if ((DRY_RUN)); then
        printf 'cd %q && env WINEPREFIX=%q WINEDEBUG=%q ' \
            "$GAME_ROOT" "$STAGE_PREFIX" "${WINEDEBUG:--all}"
        printf '%q ' "${cmd[@]}"
        printf '\n'
        exit 0
    fi
    echo "run_wine_original: plain Wine (wined3d/OpenGL), no DXVK" >&2
    cd "$GAME_ROOT"
    export WINEPREFIX="$STAGE_PREFIX"
    export WINEDEBUG=${WINEDEBUG:--all}
    exec "$WINE_BIN" SPEED2.EXE
fi

STAGING="$CACHE_ROOT/wine-orig-dxvk"
rm -rf "$STAGING"
mkdir -p "$STAGING"

if [[ -n $DXVK_SRC_DIR ]]; then
    if [[ ! -f "$DXVK_SRC_DIR/d3d9.dll" ]]; then
        echo "error: DXVK source dir has no d3d9.dll: $DXVK_SRC_DIR" >&2
        exit 1
    fi
    cp "$DXVK_SRC_DIR/d3d9.dll" "$STAGING/d3d9.dll"
    if [[ -f "$DXVK_SRC_DIR/dxgi.dll" ]]; then
        cp "$DXVK_SRC_DIR/dxgi.dll" "$STAGING/dxgi.dll"
    fi
else
    if [[ ! -f $DXVK_TARBALL ]]; then
        echo "error: DXVK archive not found: $DXVK_TARBALL" >&2
        echo "       set NFSU2_DXVK_TARBALL or NFSU2_DXVK_SRC_DIR" >&2
        exit 1
    fi
    member9=$(tar -tzf "$DXVK_TARBALL" | grep "/$DXVK_ARCH/d3d9.dll$" | head -1 || true)
    if [[ -z $member9 ]]; then
        echo "error: DXVK archive has no $DXVK_ARCH/d3d9.dll: $DXVK_TARBALL" >&2
        exit 1
    fi
    member_dxgi=$(tar -tzf "$DXVK_TARBALL" | grep "/$DXVK_ARCH/dxgi.dll$" | head -1 || true)
    extract_dir="$STAGING/.dxvk"
    mkdir -p "$extract_dir"
    members=("$member9")
    [[ -n $member_dxgi ]] && members+=("$member_dxgi")
    tar -xzf "$DXVK_TARBALL" -C "$extract_dir" "${members[@]}"
    cp "$extract_dir/$member9" "$STAGING/d3d9.dll"
    if [[ -n $member_dxgi ]]; then
        cp "$extract_dir/$member_dxgi" "$STAGING/dxgi.dll"
    fi
    rm -rf "$extract_dir"
fi

for entry in "$GAME_ROOT"/* "$GAME_ROOT"/.[!.]*; do
    [[ -e $entry ]] || continue
    name=$(basename "$entry")
    case "$name" in
        d3d9.dll|dxgi.dll) continue ;;
    esac
    ln -s "$entry" "$STAGING/$name"
done

export WINEPREFIX="$STAGE_PREFIX"
export WINEDLLOVERRIDES="d3d9=native"
export WINEDEBUG=${WINEDEBUG:--all}
export DXVK_LOG_LEVEL=${DXVK_LOG_LEVEL:-warn}
export DXVK_LOG_PATH=${DXVK_LOG_PATH:-"$STAGING"}
# Show the FPS counter by default so the Wine oracle can be compared against
# the native player telemetry (perf fps=... in work/action.log); set DXVK_HUD=
# to disable it.
export DXVK_HUD=${DXVK_HUD-fps}

cmd=(env "WINEPREFIX=$WINEPREFIX" "WINEDLLOVERRIDES=$WINEDLLOVERRIDES" \
    "WINEDEBUG=$WINEDEBUG" "DXVK_LOG_LEVEL=$DXVK_LOG_LEVEL" \
    "DXVK_LOG_PATH=$DXVK_LOG_PATH" "DXVK_HUD=$DXVK_HUD" "$WINE_BIN" "SPEED2.EXE")

echo "run_wine_original: game=$GAME_ROOT" >&2
echo "run_wine_original: prefix=$PREFIX (staged=$STAGE_PREFIX)" >&2
echo "run_wine_original: staging=$STAGING (DXVK $DXVK_ARCH, DXVK_HUD=$DXVK_HUD)" >&2
if ((DRY_RUN)); then
    printf 'cd %q && ' "$STAGING"
    printf '%q ' "${cmd[@]}"
    printf '\n'
    exit 0
fi

cd "$STAGING"
exec "${cmd[@]}"
