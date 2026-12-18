#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Self-test for scripts/test_funcional.sh using a mock player (no game assets
# or build required, only Xvfb). Validates the parser, the log/action/player
# assertions, the held duration check and the liveness/crash guard.
set -uo pipefail

cd "$(dirname "$0")/.." || exit 1
command -v Xvfb >/dev/null 2>&1 || { echo "selftest: Xvfb missing" >&2; exit 1; }

tmp_root="${NFSU2_TEST_TMP:-${TMPDIR:-/tmp}}"
mkdir -p "$tmp_root"
tmp="$(mktemp -d "$tmp_root/nfsu2-funcselftest.XXXXXX")" || exit 1
created=()
if [[ -d work/funcional ]]; then
    before="$(ls work/funcional 2>/dev/null || true)"
else
    before=""
fi

cleanup() {
    rm -rf "$tmp"
    if [[ -d work/funcional ]]; then
        while IFS= read -r entry; do
            [[ -z $entry ]] && continue
            if ! grep -qxF "$entry" <<< "$before"; then
                rm -rf "work/funcional/$entry"
            fi
        done < <(ls work/funcional 2>/dev/null || true)
    fi
    rm -f work/action.log
}
trap cleanup EXIT

mkdir -p "$tmp/game"
: > "$tmp/game/SPEED2.EXE"

mock_ok="$tmp/mock-player-ok"
cat > "$mock_ok" <<'EOF'
#!/usr/bin/env bash
echo "Found device"
echo "Guest scheduler passed"
echo "SetActionMap installed 32 actions"
echo "driving=1"
mkdir -p work
{
    printf '1000 data scan=1c offset=0 data=80 user=0 buffer=0 gate=0 mode=0 flow=0 pumpstate=0 escst=0\n'
    printf '1100 data scan=11 offset=0 data=80 user=0 buffer=0 gate=0 mode=0 flow=0 pumpstate=0 escst=0\n'
    printf '1900 data scan=11 offset=0 data=00 user=0 buffer=0 gate=0 mode=0 flow=0 pumpstate=0 escst=0\n'
    printf '2000 data scan=01 offset=0 data=80 user=0 buffer=0 gate=0 mode=0 flow=0 pumpstate=0 escst=0\n'
    printf '2100 pause active=1 flow=4 req=1\n'
} >> work/action.log
sleep 60
EOF
chmod +x "$mock_ok"

mock_crash="$tmp/mock-player-crash"
cat > "$mock_crash" <<'EOF'
#!/usr/bin/env bash
echo "Found device"
echo "Guest scheduler passed"
echo "GuestStop: simulated crash" >&2
exit 139
EOF
chmod +x "$mock_crash"

pass_conf="$tmp/pass.conf"
cat > "$pass_conf" <<'EOF'
timeout = 1
key = 10:1c,20:01
assert boot
assert frontend
assert driving
assert delivered 1c
assert delivered 01
assert action pause active=1 flow=4 req=1
assert log "Guest scheduler passed"
assert player "SetActionMap installed 32 actions"
assert held 11 500
EOF

fail_conf="$tmp/fail.conf"
cat > "$fail_conf" <<'EOF'
timeout = 1
assert boot
assert action never-emitted-marker
EOF

rc_ok=0
NFSU2_TEST_PLAYER="$mock_ok" NFSU2_TEST_GAME_ROOT="$tmp/game" \
    scripts/test_funcional.sh "$pass_conf" > "$tmp/pass.log" 2>&1 || rc_ok=$?

rc_fail=0
NFSU2_TEST_PLAYER="$mock_ok" NFSU2_TEST_GAME_ROOT="$tmp/game" \
    scripts/test_funcional.sh "$fail_conf" > "$tmp/fail.log" 2>&1 || rc_fail=$?

rc_crash=0
NFSU2_TEST_PLAYER="$mock_crash" NFSU2_TEST_GAME_ROOT="$tmp/game" \
    scripts/test_funcional.sh "$pass_conf" > "$tmp/crash.log" 2>&1 || rc_crash=$?

status=0
if [[ $rc_ok -ne 0 ]]; then
    echo "selftest: passing scenario failed (rc=$rc_ok)" >&2
    cat "$tmp/pass.log" >&2
    status=1
fi
if [[ $rc_fail -eq 0 ]]; then
    echo "selftest: negative scenario unexpectedly passed" >&2
    cat "$tmp/fail.log" >&2
    status=1
fi
if [[ $rc_crash -eq 0 ]] || ! grep -q "liveness  *FAIL" "$tmp/crash.log"; then
    echo "selftest: crash scenario was not caught by liveness guard" >&2
    cat "$tmp/crash.log" >&2
    status=1
fi

if [[ $status -eq 0 ]]; then
    echo "funcional selftest: all checks passed"
fi
exit $status
