#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Self-test for scripts/doctor.sh with fake installs (no game assets or build).
set -euo pipefail

repo_root="$(cd "$(dirname "$0")/.." && pwd)"
doctor_source="$repo_root/scripts/doctor.sh"
tmp_root="${NFSU2_TEST_TMP:-${TMPDIR:-/tmp}}"
mkdir -p "$tmp_root"
tmp="$(mktemp -d "$tmp_root/nfsu2-doctor.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT

fail_test() {
    echo "doctor_selftest: $*" >&2
    exit 1
}

expect_rc() {
    local expected=$1
    if ((last_rc != expected)); then
        echo "--- doctor output ($cur_name, rc=$last_rc, expected $expected) ---" >&2
        cat "$out" >&2
        fail_test "$cur_name: unexpected exit code"
    fi
}

expect_text() {
    grep -Fq -- "$1" "$out" || {
        echo "--- doctor output ($cur_name) ---" >&2
        cat "$out" >&2
        fail_test "$cur_name: missing text: $1"
    }
}

make_mocks() {
    local dir=$1
    local include_input=${2:-yes}
    mkdir -p "$dir"
    cat >"$dir/ldconfig" <<'EOF'
#!/bin/sh
cat <<'LIBS'
    libSDL3.so.0 (libc6,x86-64) => /usr/lib/libSDL3.so.0
    libvulkan.so.1 (libc6,x86-64) => /usr/lib/libvulkan.so.1
    libFLAC.so.14 (libc6,x86-64) => /usr/lib/libFLAC.so.14
    libmpg123.so.0 (libc6,x86-64) => /usr/lib/libmpg123.so.0
LIBS
EOF
    cat >"$dir/ldd" <<'EOF'
#!/bin/sh
echo "libc.so.6 => /lib/x86_64-linux-gnu/libc.so.6"
EOF
    if [[ $include_input == yes ]]; then
        cat >"$dir/id" <<'EOF'
#!/bin/sh
echo "input tester"
EOF
    else
        cat >"$dir/id" <<'EOF'
#!/bin/sh
echo "tester"
EOF
    fi
    chmod +x "$dir/ldconfig" "$dir/ldd" "$dir/id"
}

make_install() {
    local prefix=$1
    mkdir -p "$prefix/bin" "$prefix/libexec" "$prefix/lib" "$prefix/share/nfsu2-haldx"
    cp -f "$doctor_source" "$prefix/bin/nfsu2-doctor"
    chmod +x "$prefix/bin/nfsu2-doctor"
    printf '#!/bin/sh\nexit 0\n' >"$prefix/bin/nfsu2-player"
    printf '#!/bin/sh\nexit 0\n' >"$prefix/bin/nfsu2-input"
    printf '#!/bin/sh\nexit 0\n' >"$prefix/libexec/nfsu2-player"
    printf '#!/bin/sh\nexit 0\n' >"$prefix/libexec/haldx"
    chmod +x "$prefix/bin/nfsu2-player" "$prefix/bin/nfsu2-input" \
        "$prefix/libexec/nfsu2-player" "$prefix/libexec/haldx"
    printf 'stub cartridge\n' >"$prefix/share/nfsu2-haldx/libnfsu2_cartridge.so"
    printf 'id = nfsu2\n' >"$prefix/share/nfsu2-haldx/haldx.cartridge"
    printf 'stub haldx\n' >"$prefix/lib/libhaldx.so.0"
    printf 'stub dxvk\n' >"$prefix/lib/libdxvk_d3d9.so"
    printf 'stub rust\n' >"$prefix/lib/libgraphics_cache.so"
}

home="$tmp/home"
game_dir="$tmp/juego underground 2"
mods_dir="$tmp/mods ok"
prefix="$tmp/install"
mock_ok="$tmp/mockbin-ok"
mock_noinput="$tmp/mockbin-noinput"
mkdir -p "$home/.config/nfsu2-haldx" "$game_dir" "$mods_dir/ok" "$mods_dir/off"
printf 'MZ fake executable\n' >"$game_dir/SPEED2.EXE"
make_mocks "$mock_ok" yes
make_mocks "$mock_noinput" no
make_install "$prefix"

cat >"$mods_dir/ok/mod.ini" <<'EOF'
id = ok-native
type = native
feature = no2_regen
enabled = 1
EOF
cat >"$mods_dir/off/mod.ini" <<'EOF'
id = off-native
type = native
feature = fe_lights
enabled = 0
EOF
cat >"$home/.config/nfsu2-haldx/nfsu2-player.conf" <<EOF
# fake config with spaces and quotes
game_root = "$game_dir"
mods_dir = "$mods_dir"
language = Spanish
region = auto
EOF

out="$tmp/out.txt"
last_rc=0
cur_name=""
extra_env=()

run_doctor() {
    local doctor_bin=$1
    out=$2
    shift 2
    set +e
    (
        cd "$tmp" || exit 1
        env -u NFSU2_GAME_ROOT -u NFSU2_MODS_DIR -u NFSU2_CONFIG \
            -u NFSU2_INSTALL_PREFIX -u NFSU2_DXVK_ROOT -u NFSU2_PCRECOMP \
            -u HALD_X_PREFIX -u HALD_X_BIN -u WAYLAND_DISPLAY \
            "${extra_env[@]}" \
            HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_DATA_HOME="$home/.local/share" \
            DISPLAY=:99 PATH="$mock_ok:$PATH" \
            "$doctor_bin" "$@" >"$out" 2>&1
    )
    last_rc=$?
    set -e
}

# 1. Healthy installed layout, auto-detected prefix and XDG config.
cur_name="healthy-install"
run_doctor "$prefix/bin/nfsu2-doctor" "$out" --strict
expect_rc 0
expect_text "doctor: todo listo"
expect_text "[ OK ] config: $home/.config/nfsu2-haldx/nfsu2-player.conf"
expect_text "[ OK ] juego: $game_dir/SPEED2.EXE"
expect_text "[ OK ] DXVK Native: $prefix/lib/libdxvk_d3d9.so"
expect_text "[ OK ] mods: 1 habilitados, 1 deshabilitados"
if grep -Fq "[FAIL]" "$out" || grep -Fq "[WARN]" "$out"; then
    cat "$out" >&2
    fail_test "healthy-install produced failures/warnings"
fi

# 2. Missing game, DXVK and cartridge: exit 1 with actionable suggestions.
bad_prefix="$tmp/install-bad"
make_install "$bad_prefix"
rm -f "$bad_prefix/lib/libdxvk_d3d9.so" "$bad_prefix/share/nfsu2-haldx/libnfsu2_cartridge.so"
bad_config="$tmp/bad.conf"
cat >"$bad_config" <<EOF
game_root = $tmp/does-not-exist
EOF
cur_name="broken-install"
run_doctor "$bad_prefix/bin/nfsu2-doctor" "$out" --config "$bad_config"
expect_rc 1
expect_text "game_root no existe"
expect_text "DXVK Native ausente"
expect_text "cartucho ausente"
expect_text "reinstalá con: scripts/install.sh"
expect_text "verificá la ruta o pasá --game-root"

# 3. Warnings only: normal exit 0, --strict exit 1.
cur_name="warnings-strict"
extra_env=()
set +e
(
    cd "$tmp" || exit 1
    env -u NFSU2_GAME_ROOT -u NFSU2_MODS_DIR -u NFSU2_CONFIG \
        -u NFSU2_INSTALL_PREFIX -u NFSU2_DXVK_ROOT -u NFSU2_PCRECOMP \
        -u HALD_X_PREFIX -u HALD_X_BIN -u WAYLAND_DISPLAY \
        HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_DATA_HOME="$home/.local/share" \
        DISPLAY=:99 PATH="$mock_noinput:$PATH" \
        "$prefix/bin/nfsu2-doctor" >"$out" 2>&1
)
last_rc=$?
set -e
expect_rc 0
expect_text "grupo input"
set +e
(
    cd "$tmp" || exit 1
    env -u NFSU2_GAME_ROOT -u NFSU2_MODS_DIR -u NFSU2_CONFIG \
        -u NFSU2_INSTALL_PREFIX -u NFSU2_DXVK_ROOT -u NFSU2_PCRECOMP \
        -u HALD_X_PREFIX -u HALD_X_BIN -u WAYLAND_DISPLAY \
        HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_DATA_HOME="$home/.local/share" \
        DISPLAY=:99 PATH="$mock_noinput:$PATH" \
        "$prefix/bin/nfsu2-doctor" --strict >"$out" 2>&1
)
last_rc=$?
set -e
expect_rc 1
expect_text "--strict trata los avisos como error"

# 4. Invalid mods and conflicts are diagnosed without touching the files.
bad_mods="$tmp/mods bad"
mkdir -p "$bad_mods/tpf" "$bad_mods/postfx-a" "$bad_mods/postfx-b" "$bad_mods/malformed" \
    "$bad_mods/native-unknown"
cat >"$bad_mods/tpf/mod.ini" <<'EOF'
id = missing-tpf
type = texture-tpf
file = missing.tpf
enabled = 1
EOF
cat >"$bad_mods/postfx-a/mod.ini" <<'EOF'
id = postfx-a
type = postfx
preset = strange
lut = nope.png
enabled = 1
EOF
cat >"$bad_mods/postfx-b/mod.ini" <<'EOF'
id = postfx-b
type = postfx
enabled = 1
EOF
cat >"$bad_mods/malformed/mod.ini" <<'EOF'
id = broken
this line has no equals
EOF
cat >"$bad_mods/native-unknown/mod.ini" <<'EOF'
id = native-unknown
type = native
feature = warp_speed
enabled = 1
EOF
mods_config="$tmp/mods.conf"
cat >"$mods_config" <<EOF
game_root = "$game_dir"
mods_dir = "$bad_mods"
EOF
cur_name="bad-mods"
run_doctor "$prefix/bin/nfsu2-doctor" "$out" --config "$mods_config" --strict
expect_rc 1
expect_text "falta el TPF referenciado"
expect_text "falta la LUT referenciada"
expect_text "preset PostFX desconocido"
expect_text "varios mods PostFX activos"
expect_text "feature nativa 'warp_speed' no soportada"
expect_text "sin '='"
if [[ ! -f $bad_mods/tpf/mod.ini ]]; then
    fail_test "bad-mods: doctor modified a mod manifest"
fi

# 5. Environment overrides config and unknown config keys are warnings.
override_config="$tmp/override.conf"
cat >"$override_config" <<EOF
game_root = $tmp/wrong-game-root
bogus_key = 1
region = mars
EOF
cur_name="env-override"
extra_env=(NFSU2_GAME_ROOT="$game_dir" NFSU2_MODS_DIR="$mods_dir")
run_doctor "$prefix/bin/nfsu2-doctor" "$out" --config "$override_config"
expect_rc 0
expect_text "[ OK ] juego: $game_dir/SPEED2.EXE"
expect_text "claves desconocidas en config"
expect_text "bogus_key"
expect_text "region inválida"

# 6. Local source checkout detection (play.sh path) with fake repo artifacts.
fake_repo="$tmp/fakerepo"
fake_prefix="$tmp/haldx-anchored"
fake_pcrecomp="$tmp/pcrecomp"
mkdir -p "$fake_repo/scripts" "$fake_repo/runtime" "$fake_repo/build/bin" \
    "$fake_repo/gen" "$fake_repo/work/dxvk-native/usr/lib" \
    "$fake_repo/work/dxvk-native/usr/include/dxvk" \
    "$fake_prefix/bin" "$fake_prefix/lib" "$fake_pcrecomp/runtime/recomp32"
cp -f "$doctor_source" "$fake_repo/scripts/doctor.sh"
chmod +x "$fake_repo/scripts/doctor.sh"
printf 'cmake_minimum_required(VERSION 3.22)\n' >"$fake_repo/CMakeLists.txt"
printf 'id = nfsu2\n' >"$fake_repo/haldx.cartridge"
printf 'stub cartridge\n' >"$fake_repo/build/bin/libnfsu2_cartridge.so"
printf 'stub player\n' >"$fake_repo/build/bin/nfsu2-player"
printf 'stub rust\n' >"$fake_repo/build/bin/libgraphics_cache.so"
printf '// stub\n' >"$fake_repo/gen/recomp_funcs.h"
printf 'stub dxvk\n' >"$fake_repo/work/dxvk-native/usr/lib/libdxvk_d3d9.so"
printf '// stub\n' >"$fake_repo/work/dxvk-native/usr/include/dxvk/d3d9.h"
printf '#!/bin/sh\nexit 0\n' >"$fake_prefix/bin/haldx"
chmod +x "$fake_prefix/bin/haldx"
printf 'stub haldx\n' >"$fake_prefix/lib/libhaldx.so.0"
printf '// stub\n' >"$fake_pcrecomp/runtime/recomp32/recomp_types.h"
local_config="$tmp/local.conf"
cat >"$local_config" <<EOF
game_root = "$game_dir"
mods_dir = "$mods_dir"
EOF
cur_name="local-checkout"
extra_env=(HALD_X_PREFIX="$fake_prefix" NFSU2_PCRECOMP="$fake_pcrecomp")
run_doctor "$fake_repo/scripts/doctor.sh" "$out" --config "$local_config" --prefix "$tmp/no-install"
expect_rc 0
expect_text "checkout: $fake_repo"
expect_text "[ OK ] cartucho local: $fake_repo/build/bin/libnfsu2_cartridge.so"
expect_text "[ OK ] haldx local: $fake_prefix/bin/haldx"
expect_text "[ OK ] DXVK Native local: $fake_repo/work/dxvk-native/usr/lib/libdxvk_d3d9.so"
expect_text "se usará el build local"

echo "doctor_selftest: all checks passed"
