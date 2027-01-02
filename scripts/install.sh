#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Installs the built NFSU2 player as a self-contained desktop game: binaries,
# bundled libraries, launcher, starter config, desktop entry, optional
# AntiMicroX and the input-group fix.
set -euo pipefail

cd "$(dirname "$0")/.." || exit 1

prefix="${HOME}/.local/share/nfsu2-haldx"
game_root=""
with_antimicrox=false
with_uinput=false
skip_input_group=false
uninstall_prefix=""

usage() {
    cat <<'USAGE'
usage: scripts/install.sh [options]

  --prefix DIR            install prefix (default ~/.local/share/nfsu2-haldx)
  --game-root PATH        directory holding SPEED2.EXE (written to the new config)
  --with-antimicrox       install AntiMicroX and configure /dev/uinput
  --with-uinput           configure /dev/uinput (module + udev rule + input group)
  --skip-input-group      do not offer the 'input' group fix
  --uninstall [PREFIX]    remove an install and its desktop entry
  -h, --help              this help
USAGE
}

die() {
    echo "install: $*" >&2
    exit 1
}

package_manager() {
    if command -v pacman >/dev/null 2>&1; then
        echo pacman
    elif command -v dnf >/dev/null 2>&1; then
        echo dnf
    elif command -v apt-get >/dev/null 2>&1; then
        echo apt
    else
        echo none
    fi
}

while (($#)); do
    case "$1" in
    --prefix)
        (($# >= 2)) || die "--prefix needs a directory"
        prefix="$2"
        shift 2
        ;;
    --game-root)
        (($# >= 2)) || die "--game-root needs a path"
        game_root="$2"
        shift 2
        ;;
    --with-antimicrox)
        with_antimicrox=true
        shift
        ;;
    --with-uinput)
        with_uinput=true
        shift
        ;;
    --skip-input-group)
        skip_input_group=true
        shift
        ;;
    --uninstall)
        if (($# >= 2)) && [[ $2 != -* ]]; then
            uninstall_prefix="$2"
            shift 2
        else
            uninstall_prefix="$prefix"
            shift
        fi
        ;;
    -h | --help)
        usage
        exit 0
        ;;
    *)
        die "unknown option: $1 (see --help)"
        ;;
    esac
done

if [[ -n $uninstall_prefix ]]; then
    [[ -f $uninstall_prefix/libexec/nfsu2-player ]] ||
        die "refusing to remove '$uninstall_prefix': it does not look like an install"
    rm -rf "$uninstall_prefix"
    desktop_dir="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
    rm -f "$desktop_dir/nfsu2-haldx.desktop"
    echo "install: removed $uninstall_prefix and the desktop entry"
    exit 0
fi

# --- Sources ---------------------------------------------------------------

player_bin="build/bin/nfsu2-player"
input_bin="build/bin/nfsu2-input"
graphics_lib="build/bin/libgraphics_cache.so"
cartridge_bin="build/bin/libnfsu2_cartridge.so"
[[ -f $player_bin ]] || die "player not built at $player_bin (run: cmake -S . -B build -DCMAKE_PREFIX_PATH=~/.local/share/haldx && cmake --build build)"
[[ -f $cartridge_bin ]] || die "cartridge not built at $cartridge_bin (build the nfsu2_cartridge target too)"

haldx_prefix="${HALD_X_PREFIX:-$HOME/.local/share/haldx}"
haldx_lib="$haldx_prefix/lib/libhaldx.so.0"
haldx_bin="$haldx_prefix/bin/haldx"
[[ -f $haldx_lib ]] || die "haldx port kit not found at $haldx_lib
       install it first: ../haldx/scripts/install.sh --prefix $haldx_prefix
       (or: cmake --install ../haldx/build/release --prefix $haldx_prefix)"
[[ -x $haldx_bin ]] || die "haldx console executable not found at $haldx_bin
       install it first: ../haldx/scripts/install.sh --prefix $haldx_prefix
       (or: cmake --install ../haldx/build/release --prefix $haldx_prefix)"

dxvk_root="${NFSU2_DXVK_ROOT:-work/dxvk-native}"
dxvk_lib_dir="$dxvk_root/usr/lib"
[[ -f $dxvk_lib_dir/libdxvk_d3d9.so ]] ||
    die "DXVK Native not extracted at $dxvk_lib_dir/libdxvk_d3d9.so
       run: scripts/prepare_dxvk.sh /path/to/dxvk-native-3.1.1-*.tar.gz"

if [[ -n $game_root ]] && [[ ! -f $game_root/SPEED2.EXE ]]; then
    echo "install: warning: SPEED2.EXE not found in '$game_root'" >&2
fi

# --- System checks ---------------------------------------------------------

if ! ldconfig -p 2>/dev/null | grep 'libSDL3\.so\.0' >/dev/null; then
    echo "install: warning: system libSDL3.so.0 not found" >&2
    case "$(package_manager)" in
    pacman) echo "         Arch/CachyOS: sudo pacman -S sdl3" >&2 ;;
    apt) echo "         Debian/Ubuntu: install SDL3 from the OS or build SDL3 3.4+" >&2 ;;
    *) echo "         install SDL3 for your distribution" >&2 ;;
    esac
fi
if ! ldconfig -p 2>/dev/null | grep 'libvulkan\.so\.1' >/dev/null; then
    echo "install: warning: Vulkan loader not found (mesa-vulkan-drivers or nvidia-utils)" >&2
fi

# --- Lay out the prefix ----------------------------------------------------

if [[ -e $prefix ]] && [[ ! -f $prefix/libexec/nfsu2-player ]]; then
    die "refusing to use '$prefix': it exists and is not an install"
fi

mkdir -p "$prefix/bin" "$prefix/libexec" "$prefix/lib" "$prefix/share/nfsu2-haldx"
install -m 755 "$player_bin" "$prefix/libexec/nfsu2-player"
install -m 755 "$haldx_bin" "$prefix/libexec/haldx"
install -m 755 "$cartridge_bin" "$prefix/share/nfsu2-haldx/libnfsu2_cartridge.so"
install -m 755 scripts/doctor.sh "$prefix/bin/nfsu2-doctor"
sed 's|^library[[:space:]]*=.*|library = libnfsu2_cartridge.so|' haldx.cartridge \
    > "$prefix/share/nfsu2-haldx/haldx.cartridge"
[[ -f $input_bin ]] && install -m 755 "$input_bin" "$prefix/bin/nfsu2-input"
if [[ -f $graphics_lib ]]; then
    install -m 755 "$graphics_lib" "$prefix/lib/libgraphics_cache.so"
else
    echo "install: libgraphics_cache.so not built; using the pure C++ audio fallback"
fi
cp -f "$dxvk_lib_dir"/libdxvk_d3d9.so* "$prefix/lib/"
cp -f "$haldx_lib" "$prefix/lib/"
chmod 755 "$prefix/lib/libhaldx.so.0"

cat >"$prefix/bin/nfsu2-player" <<LAUNCHER
#!/usr/bin/env bash
# Launcher generated by nfsu2-haldx scripts/install.sh.
set -euo pipefail
here="\$(cd "\$(dirname "\$(readlink -f "\$0")")/.." && pwd)"
export LD_LIBRARY_PATH="\$here/lib\${LD_LIBRARY_PATH:+:\$LD_LIBRARY_PATH}"
if [[ \${1:-} != "" && -f \${1} ]]; then
    export HALDX_CARTRIDGE_PATH="\$here/share/nfsu2-haldx\${HALDX_CARTRIDGE_PATH:+:\$HALDX_CARTRIDGE_PATH}"
    exec "\$here/libexec/haldx" "\$1"
fi
exec "\$here/libexec/haldx" "\$here/share/nfsu2-haldx/haldx.cartridge" "\$@"
LAUNCHER
chmod 755 "$prefix/bin/nfsu2-player"
cp -f nfsu2-player.conf.example "$prefix/share/nfsu2-haldx/nfsu2-player.conf.example"
install -m 644 config/nfsu2-haldx.gamecontroller.amgp \
    "$prefix/share/nfsu2-haldx/nfsu2-haldx.gamecontroller.amgp"

# --- Starter config (never overwrites) -------------------------------------

config_dir="${XDG_CONFIG_HOME:-$HOME/.config}/nfsu2-haldx"
config_file="$config_dir/nfsu2-player.conf"
if [[ ! -f $config_file ]]; then
    mkdir -p "$config_dir"
    profile_path="$prefix/share/nfsu2-haldx/nfsu2-haldx.gamecontroller.amgp"
    if [[ -n $game_root ]]; then
        {
            echo "# Generated by scripts/install.sh."
            echo "game_root = $game_root"
            echo ""
            sed "s|^antimicrox_profile = .*|antimicrox_profile = $profile_path|" \
                nfsu2-player.conf.example
        } >"$config_file"
    else
        sed "s|^antimicrox_profile = .*|antimicrox_profile = $profile_path|" \
            nfsu2-player.conf.example >"$config_file"
    fi
    echo "install: starter config written to $config_file"
else
    echo "install: keeping existing config $config_file"
fi

# --- Desktop entry ----------------------------------------------------------

desktop_dir="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
mkdir -p "$desktop_dir"
cat >"$desktop_dir/nfsu2-haldx.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=Need for Speed: Underground 2 (haldx)
GenericName=Static-recompilation player
Comment=Runs the recompiled NFSU2 cartridge natively through the haldx HAL
Exec=$prefix/bin/nfsu2-player
Icon=input-gaming
Terminal=false
Categories=Game;
DESKTOP
if command -v desktop-file-validate >/dev/null 2>&1; then
    desktop-file-validate "$desktop_dir/nfsu2-haldx.desktop" ||
        die "desktop entry validation failed"
fi

# --- AntiMicroX (optional) ---------------------------------------------------

if $with_antimicrox; then
    case "$(package_manager)" in
    pacman)
        sudo pacman -S --needed antimicrox
        ;;
    dnf)
        sudo dnf install -y antimicrox
        ;;
    apt)
        sudo apt-get install -y antimicrox
        ;;
    none)
        echo "install: no supported package manager; install AntiMicroX manually" >&2
        ;;
    esac
fi

# --- uinput (AntiMicroX / virtual input) -------------------------------------

if $with_uinput || $with_antimicrox; then
    setup_args=()
    $skip_input_group && setup_args+=(--no-group)
    if [[ -x scripts/setup_uinput.sh ]]; then
        scripts/setup_uinput.sh "${setup_args[@]}" ||
            echo "install: warning: no se pudo configurar /dev/uinput; ejecutá scripts/setup_uinput.sh a mano" >&2
    else
        echo "install: warning: falta scripts/setup_uinput.sh" >&2
    fi
fi

# --- Input group -------------------------------------------------------------

if ! $skip_input_group && ! id -nG "$USER" 2>/dev/null | tr ' ' '\n' | grep -qx input; then
    echo "install: gamepad access needs your user in the 'input' group."
    if [[ -t 0 ]] && read -r -p "         add $USER to the 'input' group now? [y/N] " answer && [[ $answer == [yY] ]]; then
        sudo usermod -aG input "$USER"
        echo "install: added; log out and back in for it to take effect"
    else
        echo "install: run this later and re-login:"
        echo "         sudo usermod -aG input $USER"
    fi
fi

echo "install: done -> $prefix"
echo "install: play with '$prefix/bin/nfsu2-player' or the desktop entry"
