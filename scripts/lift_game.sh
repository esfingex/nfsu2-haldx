#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Convert a user-owned NFSU2 install into the native Linux player.
#
# Pipeline: validate SPEED2.EXE -> normalize analysis copy -> scan vtable/RTTI
# seeds -> catalog functions -> lift to gen/ -> build player -> install.
# gen/ and work/ are derived from the game and stay gitignored.
set -euo pipefail

cd "$(dirname "$0")/.." || exit 1
repo_root=$PWD

supported_sha256=f9dd86c054878ce6276beb07c1fd61874f7a1e4bf1f241b084c65b73e24168a7
analysis_sha256=d994613520bff971dee836f1f072580acb2e440832fa51061f8097656d5d04b1

game_root="${NFSU2_GAME_ROOT:-}"
pcrecomp="${NFSU2_PCRECOMP:-}"
dxvk_tarball="${NFSU2_DXVK_TARBALL:-}"
haldx_prefix="${HALD_X_PREFIX:-$HOME/.local/share/haldx}"
prefix="${HOME}/.local/share/nfsu2-haldx"
work_dir="work"
gen_dir="gen"
jobs="${NFSU2_JOBS:-}"
do_build=true
do_install=true
do_run=false
force=false
check_only=false
reuse_catalog=false
skip_input_group=false

usage() {
    cat <<'USAGE'
usage: scripts/lift_game.sh [options]

Converts a user-owned Need for Speed: Underground 2 (v1.3, SPEED2.EXE) into
the native Linux player. Everything derived from the game (gen/, work/) stays
local and gitignored.

Required:
  --game-root DIR        game folder containing SPEED2.EXE (or NFSU2_GAME_ROOT;
                         falls back to game_root in nfsu2-player.conf)

Options:
  --pcrecomp DIR         pcrecomp checkout (default $NFSU2_PCRECOMP or ../pcrecomp)
  --dxvk-tarball FILE    dxvk-native-3.1.1-steamrt-sniper.tar.gz if not extracted
  --haldx-prefix DIR     installed haldx prefix (default $HALD_X_PREFIX or ~/.local/share/haldx)
  --prefix DIR           install prefix (default ~/.local/share/nfsu2-haldx)
  --work-dir DIR         analysis/catalog/deps directory (default work)
  --gen-dir DIR          lifted C output directory (default gen)
  --jobs N               catalog/build parallelism (default: auto from CPU and RAM)
  --reuse-catalog        reuse work/catalog.json if it already exists
  --force                regenerate gen/ even if it already exists
  --no-build             stop after lifting
  --no-install           build but do not install
  --skip-input-group     pass --skip-input-group to scripts/install.sh
  --run                  launch the installed player after install
  --check-only           validate tools, game and pcrecomp only
  -h, --help             show this help

Examples:
  scripts/lift_game.sh --game-root "/games/Need for Speed Underground 2" \
      --dxvk-tarball ~/Downloads/dxvk-native-3.1.1-steamrt-sniper.tar.gz

  scripts/lift_game.sh --game-root "/games/Need for Speed Underground 2" --run
USAGE
}

die() {
    echo "lift_game: $*" >&2
    exit 1
}

while (($#)); do
    case "$1" in
    --game-root)
        (($# >= 2)) || die "--game-root needs a directory"
        game_root=$2
        shift 2
        ;;
    --pcrecomp)
        (($# >= 2)) || die "--pcrecomp needs a directory"
        pcrecomp=$2
        shift 2
        ;;
    --dxvk-tarball)
        (($# >= 2)) || die "--dxvk-tarball needs a file"
        dxvk_tarball=$2
        shift 2
        ;;
    --haldx-prefix)
        (($# >= 2)) || die "--haldx-prefix needs a directory"
        haldx_prefix=$2
        shift 2
        ;;
    --prefix)
        (($# >= 2)) || die "--prefix needs a directory"
        prefix=$2
        shift 2
        ;;
    --work-dir)
        (($# >= 2)) || die "--work-dir needs a directory"
        work_dir=$2
        shift 2
        ;;
    --gen-dir)
        (($# >= 2)) || die "--gen-dir needs a directory"
        gen_dir=$2
        shift 2
        ;;
    --jobs)
        (($# >= 2)) || die "--jobs needs a number"
        jobs=$2
        shift 2
        ;;
    --reuse-catalog) reuse_catalog=true; shift ;;
    --force) force=true; shift ;;
    --no-build) do_build=false; shift ;;
    --no-install) do_install=false; shift ;;
    --skip-input-group) skip_input_group=true; shift ;;
    --run) do_run=true; shift ;;
    --check-only) check_only=true; shift ;;
    -h | --help)
        usage
        exit 0
        ;;
    *) die "unknown option: $1 (see --help)" ;;
    esac
done

if [[ -z $jobs ]]; then
    jobs="$(nproc 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)"
    [[ $jobs =~ ^[1-9][0-9]*$ ]] || jobs=1
    mem_kb="$(awk '/^MemTotal:/ {print $2}' /proc/meminfo 2>/dev/null || echo 0)"
    if [[ $mem_kb =~ ^[0-9]+$ ]] && ((mem_kb > 0)); then
        by_mem=$((mem_kb / 1024 / 1024 / 6))
        ((by_mem < 1)) && by_mem=1
        if ((by_mem < jobs)); then
            jobs=$by_mem
        fi
    fi
fi
[[ $jobs =~ ^[1-9][0-9]*$ ]] || die "--jobs must be a positive integer"
if ! $do_build; then
    do_install=false
fi

haldx_lift_dir="${HALD_X_LIFT_DIR:-}"
if [[ -z $haldx_lift_dir ]]; then
    if [[ -d "$haldx_prefix/share/haldx/tools/lift" ]]; then
        haldx_lift_dir="$haldx_prefix/share/haldx/tools/lift"
    elif [[ -d "$repo_root/../haldx/tools/lift" ]]; then
        haldx_lift_dir="$repo_root/../haldx/tools/lift"
    else
        die "haldx lift tools not found (install haldx with ../haldx/scripts/install.sh --prefix $haldx_prefix or set HALD_X_LIFT_DIR)"
    fi
fi
haldx_patches_dir="${HALD_X_PATCHES_DIR:-}"
if [[ -z $haldx_patches_dir ]]; then
    if [[ -d "$haldx_prefix/share/haldx/patches/pcrecomp" ]]; then
        haldx_patches_dir="$haldx_prefix/share/haldx/patches/pcrecomp"
    elif [[ -d "$repo_root/../haldx/patches/pcrecomp" ]]; then
        haldx_patches_dir="$repo_root/../haldx/patches/pcrecomp"
    else
        die "haldx pcrecomp patches not found (install haldx with ../haldx/scripts/install.sh --prefix $haldx_prefix or set HALD_X_PATCHES_DIR)"
    fi
fi
if [[ -z $game_root && -f nfsu2-player.conf ]]; then
    game_root="$(sed -n 's/^[[:space:]]*game_root[[:space:]]*=[[:space:]]*//p' nfsu2-player.conf |
        head -n 1 | sed 's/[[:space:]]*$//')"
fi
[[ -n $game_root ]] || die "no game root; pass --game-root DIR or set NFSU2_GAME_ROOT"
[[ -d $game_root ]] || die "game root does not exist: $game_root"
game_exe="$game_root/SPEED2.EXE"
[[ -f $game_exe ]] || die "SPEED2.EXE not found in: $game_root"
if [[ -z $pcrecomp ]]; then
    pcrecomp="../pcrecomp"
fi

pcrecomp_ready() {
    local dir=$1
    [[ -f "$dir/tools/lift/lift32.py" ]] || return 1
    [[ -f "$dir/tools/pe/pe_analyze.py" ]] || return 1
    [[ -f "$dir/tools/cpp/vtable_scan.py" ]] || return 1
    [[ -f "$dir/tools/cpp/rtti.py" ]] || return 1
    [[ -f "$dir/runtime/recomp32/recomp_types.h" ]] || return 1
    grep -q 'RECOMP_X87_WINDOW' "$dir/runtime/recomp32/recomp_types.h" || return 1
    grep -q 'RECOMP_HOOK' "$dir/runtime/recomp32/recomp_types.h" || return 1
    grep -q 'hook_sites' "$dir/tools/lift/lift32.py" || return 1
    grep -q 'precise_carry' "$dir/tools/lift/lift32.py" || return 1
}

prepare_pcrecomp() {
    local candidate=$pcrecomp
    if [[ -d $candidate ]] && pcrecomp_ready "$candidate"; then
        pcrecomp_dir=$candidate
        return 0
    fi

    local src=$candidate
    if [[ ! -d $src ]]; then
        if [[ -z ${NFSU2_PCRECOMP:-} && $candidate == ../pcrecomp ]]; then
            command -v git >/dev/null 2>&1 || die "pcrecomp not found and git is unavailable"
            mkdir -p "$work_dir"
            src="$work_dir/pcrecomp-upstream"
            echo "[lift] pcrecomp not found at $candidate; cloning upstream into $src"
            rm -rf "$src"
            git clone --quiet https://github.com/sp00nznet/pcrecomp.git "$src" ||
                die "could not clone pcrecomp; clone it manually and pass --pcrecomp DIR"
        else
            die "pcrecomp not found at '$candidate'; clone https://github.com/sp00nznet/pcrecomp.git and pass --pcrecomp DIR"
        fi
    fi

    if pcrecomp_ready "$src"; then
        pcrecomp_dir=$src
        return 0
    fi

    git -C "$src" rev-parse --git-dir >/dev/null 2>&1 ||
        die "pcrecomp at '$src' is not patched and is not a git checkout"
    git -C "$src" cat-file -e '35548b8^{commit}' 2>/dev/null ||
        die "pcrecomp at '$src' does not contain upstream commit 35548b8; use a full clone"

    local dest="$work_dir/pcrecomp-patched"
    echo "[lift] applying haldx pcrecomp patches to pcrecomp 35548b8 -> $dest"
    rm -rf "$dest"
    mkdir -p "$dest"
    git -C "$src" archive 35548b8 | tar -x -C "$dest"
    local patch_file
    local found_patch=false
    for patch_file in "$haldx_patches_dir"/*.patch; do
        [[ -f $patch_file ]] || die "no patches found under $haldx_patches_dir"
        found_patch=true
        patch --batch --forward -p1 -d "$dest" <"$patch_file" >/dev/null ||
            die "failed to apply $patch_file"
    done
    $found_patch || die "no patches found under $haldx_patches_dir"
    pcrecomp_ready "$dest" || die "patched pcrecomp at $dest is missing required features"
    pcrecomp_dir=$dest
}

check_tools() {
    command -v python3 >/dev/null 2>&1 || die "python3 is required"
    command -v sha256sum >/dev/null 2>&1 || die "sha256sum is required"
    PYTHONDONTWRITEBYTECODE=1 python3 -c 'import capstone, pefile' 2>/dev/null ||
        die "Python modules capstone and pefile are required: python3 -m pip install --user capstone pefile"
    [[ -f "$haldx_lift_dir/haldx_lift.py" ]] ||
        die "haldx lift driver not found at $haldx_lift_dir/haldx_lift.py"
    if $do_build; then
        command -v cmake >/dev/null 2>&1 || die "cmake is required"
        command -v clang >/dev/null 2>&1 || die "clang is required"
        command -v clang++ >/dev/null 2>&1 || die "clang++ is required"
        command -v pkg-config >/dev/null 2>&1 || die "pkg-config is required"
        pkg-config --exists sdl3 || die "SDL3 development package not found (pkg-config sdl3)"
        [[ -f "$haldx_prefix/lib/libhaldx.so.0" || -f "$haldx_prefix/lib/libhaldx.so" ]] ||
            die "haldx not installed at '$haldx_prefix'; install it with ../haldx/scripts/install.sh --prefix $haldx_prefix (or pass --haldx-prefix DIR)"
        [[ -x "$haldx_prefix/bin/haldx" ]] ||
            die "haldx executable not installed at '$haldx_prefix/bin/haldx'; install it with ../haldx/scripts/install.sh --prefix $haldx_prefix"
        [[ -f "$work_dir/dxvk-native/usr/lib/libdxvk_d3d9.so" ]] || {
            if [[ -n $dxvk_tarball ]]; then
                [[ -f $dxvk_tarball ]] || die "DXVK tarball not found: $dxvk_tarball"
                scripts/prepare_dxvk.sh "$dxvk_tarball" "$work_dir/dxvk-native"
            else
                die "DXVK Native missing; pass --dxvk-tarball dxvk-native-3.1.1-steamrt-sniper.tar.gz or extract it to $work_dir/dxvk-native"
            fi
        }
    fi
}

check_game() {
    local actual
    actual="$(sha256sum "$game_exe" | awk '{print $1}')"
    [[ $actual == "$supported_sha256" ]] ||
        die "unsupported SPEED2.EXE (sha256 $actual); expected v1.3 $supported_sha256"
}

lift_game() {
    local args=(--project "$repo_root" --game-root "$game_root"
        --pcrecomp "$pcrecomp_dir" --work-dir "$work_dir" --gen-dir "$gen_dir")
    if grep -q -- '--jobs' "$haldx_lift_dir/haldx_lift.py"; then
        args+=(--jobs "$jobs")
    fi
    if $reuse_catalog; then
        args+=(--reuse-catalog)
    fi
    if $force; then
        args+=(--force)
    fi
    PYTHONDONTWRITEBYTECODE=1 python3 "$haldx_lift_dir/haldx_lift.py" "${args[@]}"
}

build_player() {
    local gen_abs work_abs haldx_abs
    gen_abs="$(cd "$gen_dir" && pwd)"
    work_abs="$(cd "$work_dir" && pwd)"
    haldx_abs="$(realpath "$haldx_prefix")"
    echo "[lift] configuring and building player"
    cmake -S . -B build \
        -DCMAKE_PREFIX_PATH="$haldx_abs" \
        -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
        -DNFSU2_PCRECOMP="$pcrecomp_dir" \
        -DNFSU2_GEN_DIR="$gen_abs" \
        -DDXVK_NATIVE_ROOT="$work_abs/dxvk-native"
    cmake --build build --target nfsu2_cartridge nfsu2-player nfsu2-input --parallel "$jobs"
}

install_player() {
    local work_abs haldx_abs
    work_abs="$(cd "$work_dir" && pwd)"
    haldx_abs="$(realpath "$haldx_prefix")"
    local install_args=(--prefix "$prefix" --game-root "$game_root")
    if $skip_input_group; then
        install_args+=(--skip-input-group)
    fi
    HALD_X_PREFIX="$haldx_abs" NFSU2_DXVK_ROOT="$work_abs/dxvk-native" \
        scripts/install.sh "${install_args[@]}"
}

echo "[lift] game: $game_root"
check_tools
check_game
prepare_pcrecomp
echo "[lift] pcrecomp: $pcrecomp_dir"

if $check_only; then
    PYTHONDONTWRITEBYTECODE=1 python3 "$haldx_lift_dir/haldx_lift.py" \
        --project "$repo_root" --game-root "$game_root" --pcrecomp "$pcrecomp_dir" --check-only
    echo "[lift] check passed; game, tools and pcrecomp are ready"
    exit 0
fi

if $do_run && ! $do_install; then
    die "--run requires install; remove --no-install/--no-build"
fi

lift_game
if $do_build; then
    build_player
else
    echo "[lift] lift complete; skipping build (--no-build)"
fi
if $do_install; then
    install_player
    echo "[lift] installed: $prefix/bin/nfsu2-player"
fi
if $do_run; then
    echo "[lift] launching $prefix/bin/nfsu2-player"
    exec "$prefix/bin/nfsu2-player" "$game_exe"
fi
echo "[lift] done"
