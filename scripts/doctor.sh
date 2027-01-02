#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Read-only diagnostic command for an nfsu2-haldx install or source checkout.
set -uo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo_root=""
if [[ -f "$script_dir/../CMakeLists.txt" && -d "$script_dir/../runtime" ]]; then
    repo_root="$(cd "$script_dir/.." && pwd)"
fi

default_prefix="${HOME}/.local/share/nfsu2-haldx"
if [[ -z $repo_root && $(basename "$script_dir") == bin ]]; then
    candidate_prefix="$(cd "$script_dir/.." && pwd)"
    if [[ -d "$candidate_prefix/share/nfsu2-haldx" || -x "$candidate_prefix/libexec/haldx" ]]; then
        default_prefix="$candidate_prefix"
    fi
fi

prefix="${NFSU2_INSTALL_PREFIX:-$default_prefix}"
haldx_prefix="${HALD_X_PREFIX:-}"
haldx_bin_override="${HALD_X_BIN:-}"
dxvk_root="${NFSU2_DXVK_ROOT:-}"
game_root_arg=""
mods_dir_arg=""
config_arg=""
strict=false

usage() {
    cat <<'USAGE'
usage: scripts/doctor.sh [options]

Comprueba sin modificar nada la instalación de NFSU2 (config, juego, haldx,
DXVK, build local, mods y dependencias) y sugiere cómo arreglar lo que falte.

Opciones:
  --prefix DIR        prefijo instalado (default: ~/.local/share/nfsu2-haldx)
  --haldx-prefix DIR  prefijo de haldx para el build local (env HALD_X_PREFIX)
  --dxvk-root DIR     DXVK Native extraído (env NFSU2_DXVK_ROOT)
  --game-root DIR     carpeta con SPEED2.EXE (env NFSU2_GAME_ROOT o config)
  --mods-dir DIR      carpeta de mods (env NFSU2_MODS_DIR o config)
  --config FILE       archivo nfsu2-player.conf a analizar (env NFSU2_CONFIG)
  --strict            devuelve error también si solo hay avisos
  -h, --help          muestra esta ayuda

Salida: 0 si no hay errores; 1 si hay errores (o avisos con --strict).
No ejecuta nfsu2-player, Wine ni toca archivos del juego o de los mods.
USAGE
}

die_usage() {
    echo "doctor: $*" >&2
    usage >&2
    exit 2
}

while (($#)); do
    case "$1" in
    --prefix)
        (($# >= 2)) || die_usage "--prefix necesita un directorio"
        prefix=$2
        shift 2
        ;;
    --haldx-prefix)
        (($# >= 2)) || die_usage "--haldx-prefix necesita un directorio"
        haldx_prefix=$2
        shift 2
        ;;
    --dxvk-root)
        (($# >= 2)) || die_usage "--dxvk-root necesita un directorio"
        dxvk_root=$2
        shift 2
        ;;
    --game-root)
        (($# >= 2)) || die_usage "--game-root necesita un directorio"
        game_root_arg=$2
        shift 2
        ;;
    --mods-dir)
        (($# >= 2)) || die_usage "--mods-dir necesita un directorio"
        mods_dir_arg=$2
        shift 2
        ;;
    --config)
        (($# >= 2)) || die_usage "--config necesita un archivo"
        config_arg=$2
        shift 2
        ;;
    --strict) strict=true; shift ;;
    -h | --help) usage; exit 0 ;;
    *) die_usage "opción desconocida: $1" ;;
    esac
done

if [[ -n $repo_root ]]; then
    [[ -z $haldx_prefix ]] && haldx_prefix="$HOME/.local/share/haldx"
    [[ -z $dxvk_root ]] && dxvk_root="$repo_root/work/dxvk-native"
fi

failures=0
warnings=0
oks=0

ok() {
    oks=$((oks + 1))
    printf '[ OK ] %s\n' "$*"
}

warn() {
    warnings=$((warnings + 1))
    printf '[WARN] %s\n' "$*"
}

fail() {
    failures=$((failures + 1))
    printf '[FAIL] %s\n' "$*"
}

info() {
    printf '[INFO] %s\n' "$*"
}

suggest() {
    printf '       -> %s\n' "$*"
}

section() {
    printf '\n== %s ==\n' "$*"
}

trim() {
    local value=$1
    value="${value#"${value%%[![:space:]]*}"}"
    value="${value%"${value##*[![:space:]]}"}"
    printf '%s' "$value"
}

safe_rel_path() {
    local value=$1
    [[ -n $value && $value != /* && $value != *'\\'* && $value != *:* ]] || return 1
    [[ $value != .. && $value != ../* && $value != */.. && $value != */../* ]] || return 1
    return 0
}

declare -A env_for_key=(
    [game_root]=NFSU2_GAME_ROOT
    [mods_dir]=NFSU2_MODS_DIR
    [language]=NFSU2_LANGUAGE
    [region]=NFSU2_REGION
    [skip_movies]=NFSU2_SKIP_MOVIES
    [no_audio]=HALDX_NO_AUDIO
    [cull]=HALDX_CULL
    [sampler_clamp]=HALDX_SAMPLER_CLAMP
    [guest_backbuffer]=HALDX_GUEST_BACKBUFFER
    [cpu_textures]=HALDX_CPU_TEXTURES
    [backbuffers]=HALDX_BACKBUFFERS
    [renderer]=HALDX_RENDERER
    [stall_ms]=NFSU2_STALL_MS
    [type_name]=NFSU2_TYPE_NAME
    [synthetic_keys]=NFSU2_SYNTHETIC_KEYS
    [type_name_at]=NFSU2_TYPE_NAME_AT
    [key_script]=NFSU2_KEY_SCRIPT
    [fast_start]=NFSU2_FAST_START
    [fast_start_keys]=NFSU2_FAST_START_KEYS
    [use_rust_resources]=NFSU2_USE_RUST_RESOURCES
    [keymap]=NFSU2_KEYMAP
    [padmap]=NFSU2_PADMAP
    [log_keys]=NFSU2_LOG_KEYS
    [log_level]=HALDX_LOG_LEVEL
    [telemetry]=NFSU2_TELEMETRY
    [pad_debug]=NFSU2_PAD_DEBUG
    [padbuttonmap]=NFSU2_PADBUTTONMAP
    [gamepad]=NFSU2_GAMEPAD
    [no_network]=NFSU2_NO_NETWORK
    [antimicrox_profile]=NFSU2_ANTIMICROX_PROFILE
    [antimicrox_live]=NFSU2_ANTIMICROX_LIVE
    [auto_shot_ms]=NFSU2_AUTO_SHOT_MS
    [video_driver]=SDL_VIDEODRIVER
    [virtual_pad]=NFSU2_VIRTUAL_PAD
    [light_streaks]=NFSU2_LIGHT_STREAKS
    [light_glow]=NFSU2_LIGHT_GLOW
    [overbright]=NFSU2_OVERBRIGHT
    [motion_blur]=NFSU2_MOTION_BLUR
    [bleach_bypass]=NFSU2_BLEACH_BYPASS
    [fog]=NFSU2_FOG
    [horizon_fog]=NFSU2_HORIZON_FOG
    [depth_of_field]=NFSU2_DEPTH_OF_FIELD
    [car_headlights]=NFSU2_CAR_HEADLIGHTS
    [feng_trace]=NFSU2_FENG_TRACE
    [texture_cache_mb]=NFSU2_TEXTURE_CACHE_MB
    [tpf_prefetch]=NFSU2_TPF_PREFETCH
    [tpf_prefetch_threads]=NFSU2_TPF_PREFETCH_THREADS
)

declare -A config_values=()
config_unknown=()
config_malformed=()
config_file=""

resolve_config() {
    local candidate
    if [[ -n $config_arg ]]; then
        config_file=$config_arg
        return
    fi
    if [[ -n ${NFSU2_CONFIG:-} ]]; then
        config_file=$NFSU2_CONFIG
        return
    fi
    local candidates=("$PWD/nfsu2-player.conf")
    [[ -n $repo_root && $repo_root != "$PWD" ]] && candidates+=("$repo_root/nfsu2-player.conf")
    [[ -n $prefix ]] && candidates+=("$prefix/libexec/nfsu2-player.conf" "$prefix/bin/nfsu2-player.conf")
    local xdg_base="${XDG_CONFIG_HOME:-${HOME:-}/.config}"
    candidates+=("$xdg_base/nfsu2-haldx/nfsu2-player.conf")
    for candidate in "${candidates[@]}"; do
        if [[ -r $candidate ]]; then
            config_file=$candidate
            return
        fi
    done
}

parse_config() {
    local line key value lineno=0
    while IFS= read -r line || [[ -n $line ]]; do
        lineno=$((lineno + 1))
        line=${line%$'\r'}
        line=${line%%[#;]*}
        line=$(trim "$line")
        [[ -z $line ]] && continue
        if [[ $line != *=* ]]; then
            config_malformed+=("línea $lineno: falta '='")
            continue
        fi
        key=$(trim "${line%%=*}")
        key=${key,,}
        value=$(trim "${line#*=}")
        if ((${#value} >= 2)); then
            if [[ ${value:0:1} == '"' && ${value: -1} == '"' ]] ||
                [[ ${value:0:1} == "'" && ${value: -1} == "'" ]]; then
                value=${value:1:${#value}-2}
            fi
        fi
        if [[ -z ${env_for_key[$key]+x} ]]; then
            config_unknown+=("línea $lineno: clave desconocida '$key'")
        else
            config_values[$key]=$value
        fi
    done < "$config_file"
}

effective_value() {
    local key=$1 env_name=${env_for_key[$1]}
    if [[ -n ${!env_name+x} ]]; then
        printf '%s' "${!env_name}"
    elif [[ -n ${config_values[$key]+x} ]]; then
        printf '%s' "${config_values[$key]}"
    fi
}

check_ldd() {
    local file=$1 label=$2 ld_path=$3 output
    if ! command -v ldd >/dev/null 2>&1; then
        info "ldd no disponible; no se verifican bibliotecas de $label"
        return 0
    fi
    output="$(LD_LIBRARY_PATH="$ld_path" ldd "$file" 2>&1 || true)"
    if grep -q 'not found' <<<"$output"; then
        fail "$label tiene bibliotecas sin resolver: $(grep 'not found' <<<"$output" | awk '{print $1}' | paste -sd, -)"
        suggest "revisá LD_LIBRARY_PATH y las dependencias del sistema (ldd $file)"
        return 1
    fi
    if grep -Eq 'not a dynamic executable|No such file or directory' <<<"$output"; then
        warn "$label no parece un binario dinámico válido: $file"
        return 1
    fi
    ok "$label: bibliotecas resueltas"
    return 0
}

has_lib() {
    ldconfig -p 2>/dev/null | grep -F "$1" >/dev/null
}

printf 'nfsu2 doctor — diagnóstico de solo lectura\n'
[[ -n $repo_root ]] && info "checkout: $repo_root"
info "instalación: $prefix"

# --- Configuración ---------------------------------------------------------
section "Configuración"
resolve_config
if [[ -n $config_file ]]; then
    if [[ ! -e $config_file ]]; then
        fail "config no existe: $config_file"
        suggest "corregí NFSU2_CONFIG/--config o copiá nfsu2-player.conf.example"
    elif [[ ! -r $config_file ]]; then
        fail "config sin permiso de lectura: $config_file"
    else
        parse_config
        ok "config: $config_file"
        ((${#config_unknown[@]} == 0)) ||
            warn "claves desconocidas en config (se ignoran): ${config_unknown[*]}"
        ((${#config_malformed[@]} == 0)) ||
            warn "líneas inválidas en config: ${config_malformed[*]}"
        local_language=$(effective_value language)
        local_region=$(effective_value region)
        local_log=$(effective_value log_level)
        case "$local_region" in
        "" | auto | eu | na | all) ;;
        *) warn "region inválida en config: '$local_region' (usá auto|eu|na|all)" ;;
        esac
        case "$local_log" in
        "" | trace | debug | verbose | info | warn | warning | error | quiet) ;;
        *) warn "log_level inválido en config: '$local_log' (usá trace|debug|info|warn|error|quiet)" ;;
        esac
        if [[ -n $local_language ]]; then
            ok "idioma configurado: $local_language"
        fi
    fi
else
    warn "no se encontró nfsu2-player.conf"
    suggest "copiá nfsu2-player.conf.example a nfsu2-player.conf o usá --config"
fi

# --- Juego -----------------------------------------------------------------
section "Juego"
game_root=$game_root_arg
if [[ -z $game_root ]]; then
    game_root=$(effective_value game_root)
fi

if [[ -z $game_root ]]; then
    fail "game_root sin configurar"
    suggest "usá --game-root DIR, NFSU2_GAME_ROOT=DIR o game_root = DIR en nfsu2-player.conf"
elif [[ ! -d $game_root ]]; then
    fail "game_root no existe: $game_root"
    suggest "verificá la ruta o pasá --game-root DIR"
elif [[ ! -f $game_root/SPEED2.EXE ]]; then
    fail "SPEED2.EXE no está en: $game_root"
    suggest "elegí la carpeta que contiene SPEED2.EXE (copia legal del juego)"
elif [[ ! -s $game_root/SPEED2.EXE ]]; then
    fail "SPEED2.EXE está vacío: $game_root/SPEED2.EXE"
    suggest "restaurá el ejecutable original de tu copia del juego"
else
    ok "juego: $game_root/SPEED2.EXE"
fi

# --- Instalación de escritorio --------------------------------------------
installed_complete=false
installed_present=false
[[ -e $prefix ]] && installed_present=true
if $installed_present; then
    section "Instalación ($prefix)"
    installed_complete=true
    check_installed_file() {
        local path=$1 label=$2 executable=${3:-false}
        if [[ ! -f $path ]]; then
            fail "$label ausente: $path"
            suggest "reinstalá con: scripts/install.sh --prefix \"$prefix\""
            installed_complete=false
        elif $executable && [[ ! -x $path ]]; then
            fail "$label sin permiso de ejecución: $path"
            suggest "reinstalá con: scripts/install.sh --prefix \"$prefix\""
            installed_complete=false
        else
            ok "$label: $path"
        fi
    }
    installed_player="$prefix/libexec/nfsu2-player"
    installed_cartridge="$prefix/share/nfsu2-haldx/libnfsu2_cartridge.so"
    check_installed_file "$prefix/bin/nfsu2-player" "lanzador" true
    check_installed_file "$installed_player" "player" true
    check_installed_file "$prefix/libexec/haldx" "haldx embebido" true
    check_installed_file "$installed_cartridge" "cartucho" false
    check_installed_file "$prefix/share/nfsu2-haldx/haldx.cartridge" "manifiesto" false
    check_installed_file "$prefix/lib/libhaldx.so.0" "libhaldx" false
    check_installed_file "$prefix/lib/libdxvk_d3d9.so" "DXVK Native" false
    if [[ -f $prefix/lib/libgraphics_cache.so ]]; then
        ok "kernels Rust: $prefix/lib/libgraphics_cache.so"
    else
        warn "libgraphics_cache.so ausente en la instalación; se usará el fallback C++"
        suggest "opcional: compilá libgraphics_cache.so y reinstalá"
    fi
    if [[ -x $prefix/bin/nfsu2-input ]]; then
        ok "editor de input: $prefix/bin/nfsu2-input"
    fi
    if [[ -f $installed_cartridge ]]; then
        check_ldd "$installed_cartridge" "cartucho instalado" "$prefix/lib" || installed_complete=false
    fi
    if [[ -x $prefix/libexec/haldx ]]; then
        check_ldd "$prefix/libexec/haldx" "haldx instalado" "$prefix/lib" || installed_complete=false
    fi
fi

# --- Build local y herramientas -------------------------------------------
local_complete=false
local_cartridge_ok=false
local_cartridge="$repo_root/build/bin/libnfsu2_cartridge.so"
local_player="$repo_root/build/bin/nfsu2-player"
if [[ -n $repo_root ]]; then
    section "Build local"
    if [[ -f $local_cartridge ]]; then
        ok "cartucho local: $local_cartridge"
        local_cartridge_ok=true
        if [[ -f $local_player ]]; then
            ok "player local: $local_player"
        else
            warn "player local ausente: $local_player"
            suggest "compilá con: cmake --build build --target nfsu2-player --parallel 2"
        fi
        if [[ -f $repo_root/haldx.cartridge ]]; then
            ok "manifiesto local: $repo_root/haldx.cartridge"
        else
            fail "manifiesto local ausente: $repo_root/haldx.cartridge"
            local_cartridge_ok=false
        fi

        haldx_bin=""
        haldx_lib_dir=""
        if [[ -n $haldx_bin_override ]]; then
            if [[ -x $haldx_bin_override ]]; then
                haldx_bin=$haldx_bin_override
            else
                fail "HALD_X_BIN no es ejecutable: $haldx_bin_override"
                local_cartridge_ok=false
            fi
        elif [[ -x $haldx_prefix/bin/haldx ]]; then
            haldx_bin=$haldx_prefix/bin/haldx
            haldx_lib_dir=$haldx_prefix/lib
        elif [[ -x $repo_root/../haldx/build/release/bin/haldx ]]; then
            haldx_bin=$repo_root/../haldx/build/release/bin/haldx
            haldx_lib_dir=$repo_root/../haldx/build/release/lib
            warn "haldx no está instalado en $haldx_prefix; play.sh usa el fallback de build"
            suggest "instalalo en $haldx_prefix (../haldx/scripts/install.sh --prefix \"$haldx_prefix\")"
        fi
        if [[ -n $haldx_bin ]]; then
            ok "haldx local: $haldx_bin"
        else
            fail "haldx no encontrado (probado: $haldx_prefix/bin/haldx y ../haldx/build/release/bin/haldx)"
            suggest "instalá haldx o definí HALD_X_PREFIX/HALD_X_BIN"
            local_cartridge_ok=false
        fi

        dxvk_lib_dir="$dxvk_root/usr/lib"
        dxvk_lib="$dxvk_lib_dir/libdxvk_d3d9.so"
        if [[ -e $dxvk_lib ]]; then
            ok "DXVK Native local: $dxvk_lib"
        else
            fail "DXVK Native ausente en $dxvk_root"
            suggest "extraé el paquete con: scripts/prepare_dxvk.sh /ruta/dxvk-native-3.1.1-*.tar.gz"
            local_cartridge_ok=false
        fi
        if [[ ! -f $dxvk_root/usr/include/dxvk/d3d9.h ]]; then
            warn "faltan headers de DXVK en $dxvk_root/usr/include/dxvk (solo necesario para recompilar)"
        fi
        if [[ -f $repo_root/build/bin/libgraphics_cache.so ]]; then
            ok "kernels Rust locales: $repo_root/build/bin/libgraphics_cache.so"
        else
            warn "libgraphics_cache.so ausente en build/bin; se usará el fallback C++"
        fi

        local_ld_path="$repo_root/build/bin:$dxvk_lib_dir"
        [[ -n $haldx_lib_dir ]] && local_ld_path="$local_ld_path:$haldx_lib_dir"
        check_ldd "$local_cartridge" "cartucho local" "$local_ld_path" || local_cartridge_ok=false
        if [[ -f $local_player ]]; then
            check_ldd "$local_player" "player local" "$local_ld_path" || local_cartridge_ok=false
        fi
        if $local_cartridge_ok; then
            local_complete=true
        fi
    else
        info "sin cartucho local en $local_cartridge"
        if ! $installed_present; then
            suggest "construí el proyecto con: scripts/prepare.sh --skip-deps"
        fi
    fi

    section "Herramientas de desarrollo"
    missing_tools=()
    for tool in clang clang++ cmake ninja pkg-config python3 git; do
        command -v "$tool" >/dev/null 2>&1 || missing_tools+=("$tool")
    done
    if ((${#missing_tools[@]} > 0)); then
        warn "faltan herramientas para compilar: ${missing_tools[*]}"
        suggest "instalá las dependencias con: scripts/prepare.sh (sin --skip-deps)"
    else
        ok "herramientas de build presentes (clang, cmake, ninja, pkg-config, python3, git)"
    fi
    if command -v pkg-config >/dev/null 2>&1; then
        if pkg-config --exists sdl3 2>/dev/null; then
            ok "pkg-config sdl3 presente"
        else
            warn "falta SDL3 de desarrollo (pkg-config sdl3)"
            suggest "instalá sdl3/libSDL3-dev según tu distribución"
        fi
    fi
    if command -v python3 >/dev/null 2>&1; then
        if python3 -c 'import capstone, pefile' >/dev/null 2>&1; then
            ok "módulos Python capstone/pefile presentes"
        else
            warn "faltan capstone/pefile (necesarios para levantar SPEED2.EXE con pcrecomp)"
            suggest "instalá con: python3 -m pip install --user capstone pefile"
        fi
    fi
    if [[ -f $repo_root/gen/recomp_funcs.h ]]; then
        ok "código liftado local: $repo_root/gen"
    else
        warn "gen/ no está generado (necesario para compilar el runtime)"
        suggest "generalo con: scripts/lift_game.sh --game-root \"/ruta/Need for Speed Underground 2\""
    fi
    pcrecomp_path="${NFSU2_PCRECOMP:-}"
    if [[ -z $pcrecomp_path && -f $repo_root/build/CMakeCache.txt ]]; then
        pcrecomp_path="$(sed -n 's/^NFSU2_PCRECOMP:[^=]*=//p' "$repo_root/build/CMakeCache.txt" | head -n 1)"
    fi
    if [[ -z $pcrecomp_path ]]; then
        pcrecomp_path="$repo_root/../pcrecomp"
    fi
    if [[ -f $pcrecomp_path/runtime/recomp32/recomp_types.h ]]; then
        ok "pcrecomp: $pcrecomp_path"
    else
        warn "pcrecomp no encontrado en $pcrecomp_path (necesario para lift/build)"
        suggest "cloná pcrecomp al lado del repo, definí NFSU2_PCRECOMP o pasalo a lift_game.sh --pcrecomp"
    fi
fi

# --- Selección del runtime -------------------------------------------------
section "Runtime"
if $installed_present && $local_complete; then
    ok "hay build local e instalación de escritorio"
elif $installed_present && $local_cartridge_ok; then
    info "play.sh usaría el build local, pero está incompleto"
elif $installed_present && $installed_complete; then
    ok "se usará la instalación de escritorio"
elif $local_complete; then
    ok "se usará el build local (no hay instalación de escritorio)"
elif [[ ! -e $prefix && -z $repo_root ]]; then
    fail "no se encontró ni instalación ni checkout del proyecto"
    suggest "instalá con scripts/install.sh o corré scripts/doctor.sh desde el repo"
else
    fail "no hay un runtime completo (build local o instalación)"
    suggest "revisá los FAIL anteriores; para instalar: scripts/prepare.sh"
fi

if $installed_present && $local_complete; then
    installed_player_path="$prefix/libexec/nfsu2-player"
    installed_cartridge_path="$prefix/share/nfsu2-haldx/libnfsu2_cartridge.so"
    if [[ -f $installed_player_path && -f $local_player && $local_player -nt $installed_player_path ]] ||
        [[ -f $installed_cartridge_path && $local_cartridge -nt $installed_cartridge_path ]]; then
        warn "la instalación de escritorio es anterior al build local"
        suggest "reinstalá con: scripts/install.sh --prefix \"$prefix\""
    fi
fi

# --- Sistema y dependencias ------------------------------------------------
section "Dependencias del sistema"
if command -v ldconfig >/dev/null 2>&1; then
    if has_lib 'libSDL3.so.0'; then
        ok "libSDL3.so.0 presente"
    else
        fail "falta libSDL3.so.0"
        suggest "instalá SDL3 (Arch/CachyOS: sudo pacman -S sdl3; Debian/Ubuntu: libsdl3-3.2)"
    fi
    if has_lib 'libvulkan.so.1'; then
        ok "libvulkan.so.1 presente"
    else
        fail "falta libvulkan.so.1"
        suggest "instalá el loader de Vulkan (mesa-vulkan-drivers/vulkan-icd-loader)"
    fi
    if has_lib 'libFLAC.so'; then
        ok "libFLAC presente (música FLAC de mods)"
    else
        warn "falta libFLAC; el mod de música FLAC quedará deshabilitado"
        suggest "instalá libFLAC/libflac-dev y recompilá"
    fi
    if has_lib 'libmpg123.so.0'; then
        ok "libmpg123 presente (fallback de soundtrack original)"
    else
        warn "falta libmpg123; el fallback del soundtrack original quedará deshabilitado"
        suggest "instalá libmpg123/mpg123 y recompilá"
    fi
    if [[ -e /dev/dri/renderD128 ]]; then
        ok "dispositivo de render Vulkan/DRM detectado: /dev/dri/renderD128"
    else
        info "sin /dev/dri/renderD128 visible; DXVK puede usar otro nodo o software"
    fi
else
    info "ldconfig no disponible; no se verifican bibliotecas del sistema"
fi
if [[ -n ${DISPLAY:-} || -n ${WAYLAND_DISPLAY:-} ]]; then
    ok "sesión gráfica visible (DISPLAY/WAYLAND_DISPLAY definido)"
else
    warn "no hay DISPLAY ni WAYLAND_DISPLAY; el player necesita una sesión gráfica"
    suggest "ejecutá doctor desde tu escritorio o iniciá Xvfb para pruebas"
fi
if command -v id >/dev/null 2>&1 && id -nG 2>/dev/null | tr ' ' '\n' | grep -qx input; then
    ok "usuario en el grupo input (mandos accesibles)"
else
    warn "el usuario no está en el grupo input; los mandos pueden no ser accesibles"
    suggest "sudo usermod -aG input $USER y volvé a iniciar sesión (opcional si usás teclado)"
fi
if [[ -e /sys/class/misc/uinput && -e /dev/uinput ]]; then
    if [[ -r /dev/uinput && -w /dev/uinput ]]; then
        ok "uinput cargado y accesible (AntiMicroX/teclado virtual)"
    else
        info "uinput cargado pero sin permiso de escritura; usá scripts/setup_uinput.sh si usás AntiMicroX"
    fi
else
    info "uinput no cargado; usá scripts/setup_uinput.sh si usás AntiMicroX"
fi

# --- Mods ------------------------------------------------------------------
section "Mods"
if [[ -n $mods_dir_arg ]]; then
    mods_root=$mods_dir_arg
    mods_source="--mods-dir"
else
    mods_root=$(effective_value mods_dir)
    mods_source="config/env"
    if [[ -z $mods_root ]]; then
        if [[ -d $PWD/mods ]]; then
            mods_root="$PWD/mods"
            mods_source="directorio actual"
        elif [[ -n $repo_root && -d $repo_root/mods ]]; then
            mods_root="$repo_root/mods"
            mods_source="repo"
        elif [[ -n $game_root && -d $game_root/mods ]]; then
            mods_root="$game_root/mods"
            mods_source="game_root"
        fi
    fi
fi

if [[ -z $mods_root ]]; then
    info "sin carpeta de mods (opcional); el juego corre sin mods"
elif [[ ! -d $mods_root ]]; then
    warn "mods_dir configurado no existe: $mods_root ($mods_source)"
    suggest "corregí mods_dir/NFSU2_MODS_DIR o creá la carpeta"
else
    declare -A enabled_types=()
    declare -A mod_ids=()
    declare -A native_features=()
    mod_enabled=0
    mod_disabled=0
    mod_invalid=0
    mod_ignored=0
    shopt -s nullglob
    for mod_dir in "$mods_root"/*; do
        [[ -d $mod_dir ]] || continue
        if [[ -f $mod_dir/mod.ini ]]; then
            manifest="$mod_dir/mod.ini"
        elif [[ -f $mod_dir/mod.conf ]]; then
            manifest="$mod_dir/mod.conf"
        else
            mod_ignored=$((mod_ignored + 1))
            continue
        fi
        declare -A mod_values=()
        mod_parse_errors=0
        while IFS= read -r line || [[ -n $line ]]; do
            line=${line%$'\r'}
            line=$(trim "$line")
            [[ -z $line || ${line:0:1} == '#' || ${line:0:1} == ';' ]] && continue
            if [[ $line != *=* ]]; then
                mod_parse_errors=$((mod_parse_errors + 1))
                continue
            fi
            mkey=$(trim "${line%%=*}")
            mkey=${mkey,,}
            mval=$(trim "${line#*=}")
            if [[ $mkey == exclude_texture || $mkey == hide_texture ]] && [[ -n ${mod_values[$mkey]+x} ]]; then
                mod_values[$mkey]="${mod_values[$mkey]},$mval"
            else
                mod_values[$mkey]=$mval
            fi
        done < "$manifest"
        if ((mod_parse_errors > 0)); then
            warn "mod $(basename "$mod_dir"): $mod_parse_errors línea(s) sin '=' en $manifest"
            mod_invalid=$((mod_invalid + 1))
        fi
        enabled=true
        if [[ -n ${mod_values[enabled]+x} ]]; then
            case "${mod_values[enabled],,}" in
            0 | false) enabled=false ;;
            no | off)
                warn "mod $(basename "$mod_dir"): enabled='${mod_values[enabled]}' no está soportado por el runtime (usá 0 o 1)"
                ;;
            esac
        fi
        if ! $enabled; then
            mod_disabled=$((mod_disabled + 1))
            unset mod_values
            continue
        fi
        mod_enabled=$((mod_enabled + 1))
        mod_id=${mod_values[id]:-$(basename "$mod_dir")}
        if [[ -n ${mod_ids[$mod_id]+x} ]]; then
            warn "mods duplicados con id '$mod_id': ${mod_ids[$mod_id]} y $(basename "$mod_dir")"
        fi
        mod_ids[$mod_id]=$(basename "$mod_dir")
        if [[ -n ${mod_values[overlay]+x} ]]; then
            overlay_dir=${mod_values[overlay]}
            if ! safe_rel_path "$overlay_dir"; then
                warn "mod $mod_id: ruta 'overlay' inválida: '$overlay_dir'"
                mod_invalid=$((mod_invalid + 1))
            elif [[ ! -d $mod_dir/$overlay_dir ]]; then
                warn "mod $mod_id: falta la carpeta overlay: $mod_dir/$overlay_dir"
                mod_invalid=$((mod_invalid + 1))
            fi
        fi
        mod_type=${mod_values[type]:-}
        mod_type=${mod_type,,}
        case "$mod_type" in
        texture-tpf)
            mod_file=${mod_values[file]:-}
            if [[ -z $mod_file ]] || ! safe_rel_path "$mod_file"; then
                warn "mod $mod_id: 'file' inválido o ausente"
                mod_invalid=$((mod_invalid + 1))
            elif [[ ! -s $mod_dir/$mod_file ]]; then
                warn "mod $mod_id: falta el TPF referenciado: $mod_dir/$mod_file"
                suggest "descargá el pack de texturas o desactivá $mod_id en $manifest"
                mod_invalid=$((mod_invalid + 1))
            fi
            enabled_types[texture-tpf]+=" $mod_id"
            ;;
        postfx)
            enabled_types[postfx]+=" $mod_id"
            postfx_preset=${mod_values[preset]:-default}
            postfx_preset=${postfx_preset,,}
            case "$postfx_preset" in
            default | subtle | vivid | cinematic | sharp | none | neutral) ;;
            *)
                warn "mod $mod_id: preset PostFX desconocido '$postfx_preset' (se usa default)"
                ;;
            esac
            if [[ -n ${mod_values[lut]+x} ]]; then
                lut_file=${mod_values[lut]}
                if ! safe_rel_path "$lut_file"; then
                    warn "mod $mod_id: ruta LUT inválida: '$lut_file'"
                    mod_invalid=$((mod_invalid + 1))
                elif [[ ! -f $mod_dir/$lut_file ]]; then
                    warn "mod $mod_id: falta la LUT referenciada: $mod_dir/$lut_file"
                    suggest "restaurá el archivo o desactivá $mod_id"
                    mod_invalid=$((mod_invalid + 1))
                fi
            fi
            ;;
        music)
            enabled_types[music]+=" $mod_id"
            music_dir=${mod_values[dir]:-music}
            if ! safe_rel_path "$music_dir"; then
                warn "mod $mod_id: 'dir' de música inválido: '$music_dir'"
                mod_invalid=$((mod_invalid + 1))
            elif [[ ! -d $mod_dir/$music_dir ]]; then
                warn "mod $mod_id: falta la carpeta de música: $mod_dir/$music_dir"
                suggest "creá la carpeta con FLAC o desactivá $mod_id"
                mod_invalid=$((mod_invalid + 1))
            fi
            ;;
        native)
            feature=${mod_values[feature]:-}
            feature=${feature,,}
            if [[ -z $feature ]]; then
                warn "mod $mod_id: falta 'feature' para type = native"
                mod_invalid=$((mod_invalid + 1))
            else
                case "$feature" in
                no2_regen | rubberband | unique_visuals | fe_lights | drag_steering) ;;
                *)
                    warn "mod $mod_id: feature nativa '$feature' no soportada (mod ignorado)"
                    mod_invalid=$((mod_invalid + 1))
                    unset mod_values
                    continue
                    ;;
                esac
                if [[ $feature == rubberband && -n ${mod_values[mode]+x} ]]; then
                    rb_mode=${mod_values[mode],,}
                    case "$rb_mode" in
                    "" | off | noboost | original | on | default) ;;
                    *) warn "mod $mod_id: modo rubberband desconocido '${mod_values[mode]}' (se usa off)" ;;
                    esac
                fi
                enabled_types[native]+=" $mod_id"
                if [[ -n ${native_features[$feature]+x} ]]; then
                    warn "mods nativos en conflicto para '$feature': ${native_features[$feature]} y $mod_id"
                fi
                native_features[$feature]=$mod_id
            fi
            ;;
        overlay | file-overlay)
            enabled_types[overlay]+=" $mod_id"
            ;;
        "")
            warn "mod $mod_id: manifiesto sin 'type'"
            mod_invalid=$((mod_invalid + 1))
            ;;
        *)
            warn "mod $mod_id: type '$mod_type' no soportado (se ignora)"
            ;;
        esac
        unset mod_values
    done
    shopt -u nullglob

    if [[ -n ${enabled_types[postfx]:-} ]]; then
        read -ra postfx_mods <<<"${enabled_types[postfx]}"
        if ((${#postfx_mods[@]} > 1)); then
            warn "varios mods PostFX activos (${enabled_types[postfx]# }); solo se aplica el de mayor prioridad"
        fi
    fi
    if [[ -n ${enabled_types[music]:-} ]]; then
        read -ra music_mods <<<"${enabled_types[music]}"
        if ((${#music_mods[@]} > 1)); then
            warn "varios mods de música activos (${enabled_types[music]# }); solo se usa uno"
        fi
    fi
    if ((mod_enabled == 0)); then
        ok "mods: carpeta $mods_root sin mods activos (0 habilitados, $mod_disabled deshabilitados)"
    else
        ok "mods: $mod_enabled habilitados, $mod_disabled deshabilitados en $mods_root ($mods_source)"
    fi
    [[ -n ${enabled_types[texture-tpf]:-} ]] &&
        info "texturas activas:${enabled_types[texture-tpf]}"
    [[ -n ${enabled_types[postfx]:-} ]] && info "PostFX activos:${enabled_types[postfx]}"
    [[ -n ${enabled_types[music]:-} ]] && info "música activa:${enabled_types[music]}"
    if ((mod_invalid > 0)); then
        warn "$mod_invalid mod(s) con problemas; revisá los avisos de arriba"
    fi
    if ((mod_ignored > 0)); then
        info "$mod_ignored carpeta(s) en mods sin mod.ini/mod.conf (ignoradas)"
    fi
fi

# --- Resumen ---------------------------------------------------------------
echo
if ((failures > 0)); then
    echo "doctor: $failures error(es) y $warnings aviso(s); revisá las sugerencias [FAIL]."
    exit 1
fi
if ((warnings > 0)); then
    echo "doctor: $oks comprobación(es) OK, $warnings aviso(s); no hay errores bloqueantes."
    if $strict; then
        echo "doctor: --strict trata los avisos como error." >&2
        exit 1
    fi
    exit 0
fi
echo "doctor: todo listo ($oks comprobaciones OK)."
exit 0
