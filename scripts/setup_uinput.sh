#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Configure Linux /dev/uinput for AntiMicroX / virtual input devices:
# load the uinput module at boot, add the udev rule and (optionally) add the
# target user to the 'input' group. Idempotent; needs root via sudo.
set -euo pipefail

rule_file="/etc/udev/rules.d/99-uinput-input.rules"
module_file="/etc/modules-load.d/uinput.conf"
rule_line='KERNEL=="uinput", SUBSYSTEM=="misc", GROUP="input", MODE="0660", OPTIONS+="static_node=uinput", TAG+="uaccess"'
target_user="${SUDO_USER:-${USER:-}}"
skip_group=false
dry_run=false

usage() {
    cat <<'USAGE'
usage: scripts/setup_uinput.sh [options]

Configura /dev/uinput para AntiMicroX/teclado virtual: carga el módulo uinput
al arrancar, instala la regla udev y agrega el usuario al grupo input.

Opciones:
  --user USER     usuario a agregar al grupo input (default: $SUDO_USER o $USER)
  --no-group      no modificar el grupo input (solo módulo + regla udev)
  --dry-run       mostrar las acciones sin ejecutarlas
  -h, --help      muestra esta ayuda
USAGE
}

die() {
    echo "setup_uinput: $*" >&2
    exit 1
}

while (($#)); do
    case "$1" in
    --user)
        (($# >= 2)) || { echo "setup_uinput: --user necesita un usuario" >&2; usage >&2; exit 2; }
        target_user=$2
        shift 2
        ;;
    --no-group) skip_group=true; shift ;;
    --dry-run) dry_run=true; shift ;;
    -h | --help) usage; exit 0 ;;
    *) echo "setup_uinput: opción desconocida: $1" >&2; usage >&2; exit 2 ;;
    esac
done

if $dry_run; then
    run_root() {
        printf '+'
        printf ' %q' "$@"
        printf '\n'
    }
elif [[ ${EUID:-$(id -u)} -eq 0 ]]; then
    run_root() { "$@"; }
else
    command -v sudo >/dev/null 2>&1 ||
        die "se necesita sudo (o ejecutá como root) para instalar la regla udev y cargar uinput"
    run_root() { sudo "$@"; }
fi

write_root_file() {
    local path=$1 content=$2
    if $dry_run; then
        printf '+ escribir %s: %s\n' "$path" "$content"
    else
        printf '%s\n' "$content" | run_root tee "$path" >/dev/null
    fi
}

run_root mkdir -p /etc/modules-load.d /etc/udev/rules.d
write_root_file "$module_file" uinput
write_root_file "$rule_file" "$rule_line"

run_root modprobe uinput
if ! $dry_run; then
    for _ in $(seq 1 20); do
        [[ -e /sys/class/misc/uinput && -e /dev/uinput ]] && break
        sleep 0.1
    done
fi
run_root udevadm control --reload-rules
# After modprobe the device exists in /sys; trigger both by node and sysname
# for compatibility with older udevadm versions.
run_root udevadm trigger --action=add --name-match=/dev/uinput ||
    run_root udevadm trigger --action=add --sysname-match=uinput || true

added_group=false
if ! $skip_group && [[ -n $target_user && $target_user != root ]]; then
    if id -u "$target_user" >/dev/null 2>&1; then
        if id -nG "$target_user" 2>/dev/null | tr ' ' '\n' | grep -qx input; then
            echo "setup_uinput: $target_user ya está en el grupo input"
        else
            run_root usermod -aG input "$target_user"
            added_group=true
            echo "setup_uinput: $target_user agregado al grupo input"
        fi
    else
        echo "setup_uinput: aviso: usuario '$target_user' no existe; no se modifica el grupo" >&2
    fi
fi

if $dry_run; then
    echo "setup_uinput: dry-run completado"
    exit 0
fi

echo -n "setup_uinput: /dev/uinput: "
if [[ -e /sys/class/misc/uinput ]]; then
    echo "módulo uinput cargado"
else
    echo "módulo uinput NO cargado" >&2
    exit 1
fi
ls -l /dev/uinput 2>/dev/null || true
if [[ -r /dev/uinput && -w /dev/uinput ]]; then
    echo "setup_uinput: /dev/uinput accesible para el usuario actual"
elif $added_group; then
    echo "setup_uinput: cerrá sesión y volvé a entrar (o reiniciá) para usar el grupo input"
else
    echo "setup_uinput: si AntiMicroX sigue sin acceso, cerrá sesión y volvé a entrar (grupo input/uaccess)"
fi
