#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Prepara NFSU2: instala dependencias del sistema, compila haldx y el cartucho,
# levanta el juego del usuario con pcrecomp + parches de haldx (si falta gen/)
# e instala el jugador de escritorio.
set -euo pipefail

cd "$(dirname "$0")/.." || exit 1
repo_root=$PWD

game_root="${NFSU2_GAME_ROOT:-}"
dxvk_tarball="${NFSU2_DXVK_TARBALL:-}"
haldx_prefix="${HALD_X_PREFIX:-$HOME/.local/share/haldx}"
haldx_source="${HALD_X_SOURCE:-$repo_root/../haldx}"
prefix="${HOME}/.local/share/nfsu2-haldx"
work_dir="work"
gen_dir="gen"
pcrecomp="${NFSU2_PCRECOMP:-}"
jobs="${NFSU2_JOBS:-}"
skip_deps=false
skip_haldx=false
skip_lift=false
no_install=false
run_player=false
skip_input_group=false
reuse_catalog=false
force_lift=false
assume_yes=false

usage() {
    cat <<'USAGE'
usage: scripts/prepare.sh [options]

Prepara NFSU2: instala las librerías del sistema según la distribución,
compila e instala haldx, prepara DXVK Native, levanta el SPEED2.EXE del
usuario (si hace falta gen/) con pcrecomp y los parches de haldx, compila el
cartucho/player y lo instala como juego de escritorio.

Requisitos: Linux, una copia legal de NFSU2 (SPEED2.EXE) y DXVK Native
(dxvk-native-3.1.1-steamrt-sniper.tar.gz o ya extraído en work/dxvk-native).

Opciones:
  --game-root DIR        carpeta con SPEED2.EXE (o variable NFSU2_GAME_ROOT)
  --dxvk-tarball FILE    tarball de DXVK Native si no está extraído
  --haldx-source DIR     checkout de haldx (default: ../haldx)
  --haldx-prefix DIR     prefijo donde se instala haldx (default: ~/.local/share/haldx)
  --prefix DIR           prefijo del juego instalado (default: ~/.local/share/nfsu2-haldx)
  --pcrecomp DIR         checkout de pcrecomp (default: $NFSU2_PCRECOMP o ../pcrecomp)
  --work-dir DIR         carpeta de trabajo/DXVK (default: work)
  --gen-dir DIR          C liftado (default: gen)
  --jobs N               paralelismo de catalogación y compilación (default: automático según CPU y RAM)
  --skip-deps            no instala paquetes del sistema
  --skip-haldx           usa el haldx ya instalado en --haldx-prefix
  --skip-lift            no vuelve a levantar el juego; compila el gen/ actual
  --force                regenera gen/ aunque exista (pasa a lift_game.sh)
  --reuse-catalog        reutiliza work/catalog.json si existe
  --skip-input-group     no ofrece agregar el usuario al grupo input
  --no-install           compila sin instalar el juego de escritorio
  --run                  lanza el jugador instalado al terminar
  -y, --yes              no pide confirmación al mostrar el plan
  -h, --help             muestra esta ayuda

Ejemplo:
  scripts/prepare.sh --game-root "/ruta/Need for Speed Underground 2" \
      --dxvk-tarball ~/Descargas/dxvk-native-3.1.1-steamrt-sniper.tar.gz

Después de la primera preparación, para recompilar cambios de código:
  scripts/prepare.sh --skip-deps --skip-haldx --skip-lift
Para jugar ya preparado:
  scripts/play.sh
USAGE
}

die() {
    echo "nfsu2 prepare: $*" >&2
    exit 1
}

die_usage() {
    echo "nfsu2 prepare: $*" >&2
    usage >&2
    exit 2
}

detect_jobs() {
    local cpus mem_kb mem_gb by_mem
    cpus="$(nproc 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)"
    [[ $cpus =~ ^[1-9][0-9]*$ ]] || cpus=1
    mem_kb="$(awk '/^MemTotal:/ {print $2}' /proc/meminfo 2>/dev/null || echo 0)"
    if [[ $mem_kb =~ ^[0-9]+$ ]] && ((mem_kb > 0)); then
        mem_gb=$((mem_kb / 1024 / 1024))
        # Un TU de gen/recomp_*.c puede usar varios GB al optimizar con clang.
        by_mem=$((mem_gb / 6))
        ((by_mem < 1)) && by_mem=1
        if ((by_mem < cpus)); then
            cpus=$by_mem
        fi
    fi
    echo "$cpus"
}

while (($#)); do
    case "$1" in
    --game-root)
        (($# >= 2)) || die_usage "--game-root needs a directory"
        game_root=$2
        shift 2
        ;;
    --dxvk-tarball)
        (($# >= 2)) || die_usage "--dxvk-tarball needs a file"
        dxvk_tarball=$2
        shift 2
        ;;
    --haldx-source)
        (($# >= 2)) || die_usage "--haldx-source needs a directory"
        haldx_source=$2
        shift 2
        ;;
    --haldx-prefix)
        (($# >= 2)) || die_usage "--haldx-prefix needs a directory"
        haldx_prefix=$2
        shift 2
        ;;
    --prefix)
        (($# >= 2)) || die_usage "--prefix needs a directory"
        prefix=$2
        shift 2
        ;;
    --pcrecomp)
        (($# >= 2)) || die_usage "--pcrecomp needs a directory"
        pcrecomp=$2
        shift 2
        ;;
    --work-dir)
        (($# >= 2)) || die_usage "--work-dir needs a directory"
        work_dir=$2
        shift 2
        ;;
    --gen-dir)
        (($# >= 2)) || die_usage "--gen-dir needs a directory"
        gen_dir=$2
        shift 2
        ;;
    --jobs)
        (($# >= 2)) || die_usage "--jobs needs a positive number"
        jobs=$2
        shift 2
        ;;
    --skip-deps) skip_deps=true; shift ;;
    --skip-haldx) skip_haldx=true; shift ;;
    --skip-lift) skip_lift=true; shift ;;
    --force) force_lift=true; shift ;;
    --reuse-catalog) reuse_catalog=true; shift ;;
    --skip-input-group) skip_input_group=true; shift ;;
    --no-install) no_install=true; shift ;;
    --run) run_player=true; shift ;;
    -y | --yes) assume_yes=true; shift ;;
    -h | --help) usage; exit 0 ;;
    *) die_usage "unknown option: $1" ;;
    esac
done

if [[ -z $jobs ]]; then
    jobs="$(detect_jobs)"
fi
[[ $jobs =~ ^[1-9][0-9]*$ ]] || die_usage "--jobs must be a positive integer"
if $run_player && $no_install; then
    die_usage "--run necesita instalación; quitá --no-install"
fi

if [[ -z $game_root && -f nfsu2-player.conf ]]; then
    game_root="$(sed -n 's/^[[:space:]]*game_root[[:space:]]*=[[:space:]]*//p' nfsu2-player.conf |
        head -n 1 | sed 's/[[:space:]]*$//')"
fi
if command -v realpath >/dev/null 2>&1; then
    [[ -n $haldx_prefix ]] && haldx_prefix="$(realpath -m "$haldx_prefix")"
    [[ -n $haldx_source ]] && haldx_source="$(realpath -m "$haldx_source")"
    [[ -n $pcrecomp ]] && pcrecomp="$(realpath -m "$pcrecomp")"
fi

detect_pm() {
    if command -v pacman >/dev/null 2>&1; then
        echo pacman
    elif command -v apt-get >/dev/null 2>&1; then
        echo apt
    elif command -v dnf >/dev/null 2>&1; then
        echo dnf
    elif command -v zypper >/dev/null 2>&1; then
        echo zypper
    elif command -v apk >/dev/null 2>&1; then
        echo apk
    elif command -v xbps-install >/dev/null 2>&1; then
        echo xbps
    else
        echo none
    fi
}

run_privileged() {
    if [[ ${EUID:-$(id -u)} -eq 0 ]]; then
        "$@"
    elif command -v sudo >/dev/null 2>&1; then
        sudo "$@"
    else
        die "se necesitan permisos de root para instalar paquetes; corré como root o instalá las dependencias manualmente"
    fi
}

install_dependencies() {
    local pm os_name
    pm="$(detect_pm)"
    if [[ $(uname -s) != Linux ]]; then
        die "este preparador es para Linux (DXVK Native/SDL3 del player); en macOS usá ../haldx/scripts/prepare.sh"
    fi
    os_name="$(. /etc/os-release 2>/dev/null && echo "${PRETTY_NAME:-${NAME:-Linux}}" || echo Linux)"
    echo "[nfsu2] sistema: $os_name (gestor: $pm)"
    case "$pm" in
    pacman)
        run_privileged pacman -S --needed --noconfirm \
            base-devel clang cmake ninja git pkgconf python python-pip patch tar \
            zlib flac mpg123 sdl3 vulkan-icd-loader rust
        ;;
    apt)
        run_privileged apt-get update
        run_privileged env DEBIAN_FRONTEND=noninteractive apt-get install -y \
            build-essential clang cmake ninja-build pkg-config git python3 python3-pip \
            patch tar zlib1g-dev libflac-dev libmpg123-dev libvulkan1 libsdl3-dev cargo rustc
        ;;
    dnf)
        run_privileged dnf install -y \
            clang cmake ninja-build pkgconf-pkg-config git python3 python3-pip \
            patch tar zlib-devel flac-devel mpg123-devel vulkan-loader SDL3-devel cargo rust
        ;;
    zypper)
        run_privileged zypper --non-interactive install \
            clang cmake ninja pkg-config git python3 python3-pip \
            patch tar zlib-devel flac-devel mpg123-devel libvulkan1 SDL3-devel cargo rust
        ;;
    apk)
        run_privileged apk add --no-cache \
            clang cmake ninja pkgconf git python3 py3-pip \
            patch tar zlib-dev flac-dev mpg123-dev vulkan-loader sdl3-dev cargo rust
        ;;
    xbps)
        run_privileged xbps-install -Sy \
            clang cmake ninja pkg-config git python3 python3-pip \
            patch tar zlib-devel libflac-devel mpg123-devel vulkan-loader SDL3-devel cargo rust
        ;;
    *)
        die "no reconozco el gestor de paquetes; instalá manualmente clang, cmake, ninja, pkg-config, git, python3, zlib, libFLAC, libmpg123, SDL3 y Vulkan loader (o usá --skip-deps)"
        ;;
    esac
    if command -v python3 >/dev/null 2>&1 &&
        ! python3 -c 'import capstone, pefile' >/dev/null 2>&1; then
        echo "[nfsu2] instalando módulos Python capstone y pefile..."
        python3 -m pip install --user --disable-pip-version-check capstone pefile ||
            python3 -m pip install --user --disable-pip-version-check --break-system-packages capstone pefile ||
            die "no se pudieron instalar capstone/pefile (necesarios para levantar SPEED2.EXE)"
    fi
}

print_plan() {
    echo "[prepare] Esto es lo que se va a hacer:"
    $skip_deps || echo "  - instalar dependencias del sistema que falten (compilador, cmake, SDL3, FLAC/MPG123, Rust...)"
    if $skip_haldx; then
        echo "  - usar haldx ya instalado en $haldx_prefix"
    else
        echo "  - compilar e instalar haldx en $haldx_prefix"
    fi
    if [[ -n $dxvk_tarball ]]; then
        echo "  - extraer DXVK Native en $work_dir/dxvk-native"
    else
        echo "  - usar DXVK Native en $work_dir/dxvk-native"
    fi
    if $skip_lift; then
        echo "  - reutilizar el C liftado actual en $gen_dir"
    else
        echo "  - analizar tu copia legal del juego: '${game_root:-<falta --game-root>}/SPEED2.EXE'"
        echo "    y levantar el código C local con pcrecomp + los parches de haldx (gen/)"
        echo "    tu carpeta del juego original no se modifica"
    fi
    echo "  - compilar el cartucho y el player"
    if $no_install; then
        echo "  - no instalar (--no-install)"
    else
        echo "  - instalar el juego en $prefix (lanzador + entrada de escritorio)"
    fi
    echo "  - paralelismo de catalogación/compilación: $jobs jobs (automático según CPU/RAM; fijalo con --jobs N)"
    echo "  - lo generado en gen/ y work/ queda solo en este equipo; no se sube a GitHub"
    echo "  - puede tardar varios minutos y usar bastante RAM"
    if $run_player; then
        echo "  - al terminar, abrir el juego"
    fi
    return 0
}

print_plan
if ! $assume_yes && [[ -t 0 && -t 1 ]]; then
    read -r -p "[prepare] ¿Continuar? [Y/n] " answer
    if [[ $answer =~ ^[nN] ]]; then
        echo "[prepare] cancelado"
        exit 1
    fi
fi

if ! $skip_deps; then
    install_dependencies
fi

if [[ $(uname -s) != Linux ]]; then
    die "el player de NFSU2 es Linux-first (SDL3 + DXVK Native); usá Linux"
fi
for tool in cmake ninja clang clang++ pkg-config python3; do
    command -v "$tool" >/dev/null 2>&1 || die "falta '$tool'; instalá las dependencias o corré sin --skip-deps"
done
pkg-config --exists sdl3 2>/dev/null || die "falta SDL3 de desarrollo (pkg-config sdl3); instalá SDL3 3.2+ o corré sin --skip-deps"
if [[ -z $pcrecomp && -d "$repo_root/../pcrecomp" ]]; then
    pcrecomp="$repo_root/../pcrecomp"
fi
if ! $skip_lift && ! python3 -c 'import capstone, pefile' >/dev/null 2>&1; then
    die "faltan los módulos Python capstone/pefile; corré sin --skip-deps o instalalos con pip"
fi

# --- DXVK Native -----------------------------------------------------------
case "$work_dir" in
/*) ;;
*) work_dir="$repo_root/$work_dir" ;;
esac
case "$gen_dir" in
/*) ;;
*) gen_dir="$repo_root/$gen_dir" ;;
esac
dxvk_root="$work_dir/dxvk-native"
if [[ -n $dxvk_tarball ]]; then
    [[ -f $dxvk_tarball ]] || die "no existe el tarball de DXVK: $dxvk_tarball"
    scripts/prepare_dxvk.sh "$dxvk_tarball" "$dxvk_root"
fi
if [[ ! -f "$dxvk_root/usr/include/dxvk/d3d9.h" || ! -f "$dxvk_root/usr/lib/libdxvk_d3d9.so" ]]; then
    die "falta DXVK Native en $dxvk_root
       descargá dxvk-native-3.1.1-steamrt-sniper.tar.gz y pasá --dxvk-tarball FILE,
       o extraé el paquete en $dxvk_root"
fi
dxvk_include="$dxvk_root/usr/include/dxvk"

# --- haldx -----------------------------------------------------------------
if ! $skip_haldx; then
    [[ -d $haldx_source ]] || die "no encuentro el checkout de haldx en '$haldx_source'
       cloná haldx al lado del repo (../haldx) o pasá --haldx-source DIR"
    [[ -x "$haldx_source/scripts/prepare.sh" || -f "$haldx_source/scripts/prepare.sh" ]] ||
        die "haldx no tiene scripts/prepare.sh en '$haldx_source'"
    echo "[nfsu2] compilando e instalando haldx en $haldx_prefix..."
    "$haldx_source/scripts/prepare.sh" --skip-deps --prefix "$haldx_prefix" \
        --dxvk-include "$dxvk_include" --jobs "$jobs"
fi
[[ -f "$haldx_prefix/lib/libhaldx.so.0" || -f "$haldx_prefix/lib/libhaldx.so" ]] ||
    die "no encuentro haldx instalado en '$haldx_prefix'
       instalalo con: ../haldx/scripts/install.sh --prefix $haldx_prefix
       (o corré sin --skip-haldx / pasá --haldx-prefix DIR)"
[[ -x "$haldx_prefix/bin/haldx" ]] ||
    die "no encuentro '$haldx_prefix/bin/haldx'; instalalo con ../haldx/scripts/install.sh --prefix $haldx_prefix (o corré sin --skip-haldx)"
if [[ -f "$haldx_prefix/lib/libhaldx_d3d9.a" || -f "$haldx_prefix/lib/libhaldx_d3d9.so" ]]; then
    :
else
    die "haldx instalado en '$haldx_prefix' no tiene el puente D3D9; recompilalo con DXVK Native (sin --skip-haldx)"
fi

# --- NFSU2 -----------------------------------------------------------------
if ! $skip_lift; then
    if [[ -z $game_root ]]; then
        die "falta --game-root DIR (carpeta con SPEED2.EXE) o game_root en nfsu2-player.conf"
    fi
    [[ -d $game_root ]] || die "game_root no existe: $game_root"
    [[ -f "$game_root/SPEED2.EXE" ]] || die "SPEED2.EXE no está en: $game_root"
    lift_args=(--game-root "$game_root" --haldx-prefix "$haldx_prefix" --prefix "$prefix"
        --work-dir "$work_dir" --gen-dir "$gen_dir" --jobs "$jobs")
    [[ -n $pcrecomp ]] && lift_args+=(--pcrecomp "$pcrecomp")
    [[ -n $dxvk_tarball ]] && lift_args+=(--dxvk-tarball "$dxvk_tarball")
    $reuse_catalog && lift_args+=(--reuse-catalog)
    $force_lift && lift_args+=(--force)
    $skip_input_group && lift_args+=(--skip-input-group)
    $no_install && lift_args+=(--no-install)
    $run_player && lift_args+=(--run)
    scripts/lift_game.sh "${lift_args[@]}"
else
    cmake_args=(-S . -B build "-DCMAKE_PREFIX_PATH=$haldx_prefix"
        -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
        "-DDXVK_NATIVE_ROOT=$dxvk_root")
    [[ -n $pcrecomp ]] && cmake_args+=("-DNFSU2_PCRECOMP=$pcrecomp")
    echo "[nfsu2] compilando el cartucho con el gen/ actual..."
    cmake "${cmake_args[@]}"
    cmake --build build --parallel "$jobs"
    if ! $no_install; then
        install_args=(--prefix "$prefix")
        [[ -n $game_root ]] && install_args+=(--game-root "$game_root")
        $skip_input_group && install_args+=(--skip-input-group)
        HALD_X_PREFIX="$haldx_prefix" NFSU2_DXVK_ROOT="$dxvk_root" \
            scripts/install.sh "${install_args[@]}"
        echo "[nfsu2] instalado en: $prefix"
        if $run_player; then
            if [[ -n $game_root ]]; then
                exec "$prefix/bin/nfsu2-player" "$game_root/SPEED2.EXE"
            fi
            exec "$prefix/bin/nfsu2-player"
        fi
    fi
fi
if $no_install; then
    echo "[nfsu2] compilado sin instalar; para jugar desde el build local: ./scripts/play.sh"
else
    echo "[nfsu2] listo. Para jugar: ./scripts/play.sh (o $prefix/bin/nfsu2-player)"
fi
