#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Functional E2E harness for nfsu2-player.
#
# Runs the player unattended under a virtual X display with a scripted key
# timeline, then asserts per-feature verdicts from the runtime logs:
#   - player.log  stderr markers (DXVK, guest boot, SetActionMap, movies)
#   - action.log  guest-thread delivery columns (copy of work/action.log)
#
# Scenarios live in tests/funcional/*.conf:
#   timeout = <seconds>       run bound (default 100)
#   skip_movies = 1           fast boot (default 0)
#   trace_movies = 1          NFSU2_MOVIE_TRACE for the intro chain (default 0)
#   key=<ms>:<scan>[:hold]    timeline entry (repeatable; joined with ,)
#   assert <type> [arg]       boot | movies | frontend | driving |
#                             delivered <scan> | state <scan> | esc_frontend |
#                             held <scan> <ms> | log <text> |
#                             action <text> | player <text>
#
# log matches text in player.log or action.log; action only in action.log;
# player only in player.log (fixed-string grep).
#
# Liveness guard (always applied): the player must stay alive until the runner
# kills it at timeout (exit code 124). Early exits or crash markers in
# player.log fail the scenario even if every explicit assert matched.
#
# Key scans are DIK codes: 01 Esc, 0f Tab, 1c Enter, 32 M,
# 11 W, 1e A, 1f S, 20 D, c8 Up, d0 Down, cb Left, cd Right.
#
# Per run: work/funcional/<stamp>-<name>/ (test.conf, player.log, action.log,
# nfsu2-player_d3d9.log, report.txt). Exit 0 only when every assert passes.
# DXVK_LOG_PATH points at the run directory so DXVK does not leave its log
# in the repository root. The frontend-overlay gap
# (M/Esc/Tab actions inside free roam) is a known-gap with no assertion until
# the screen-system milestone lands.
set -uo pipefail

cd "$(dirname "$0")/.." || exit 1

PLAYER=${NFSU2_TEST_PLAYER:-./build/bin/nfsu2-player}
DISPLAY_NO=${NFSU2_TEST_DISPLAY:-99}
WORKDIR=work/funcional
STAMP=$(date +%Y%m%d-%H%M%S)

fail() { echo "test_funcional: $*" >&2; exit 1; }

[[ -x $PLAYER ]] || fail "no $PLAYER — build first (cmake --build build --target nfsu2-player --parallel 2)"
command -v Xvfb >/dev/null 2>&1 || fail "Xvfb missing (package xorg-server-xvfb)"

game_root=${NFSU2_TEST_GAME_ROOT:-$(sed -n 's/^game_root[[:space:]]*=[[:space:]]*//p' nfsu2-player.conf 2>/dev/null | head -1)}
[[ -n $game_root ]] || fail "no game_root: set NFSU2_TEST_GAME_ROOT or game_root in nfsu2-player.conf"
[[ -f $game_root/SPEED2.EXE ]] || fail "game_root has no SPEED2.EXE: $game_root"

scenarios=()
if [[ $# -gt 0 ]]; then
    scenarios=("$@")
else
    for f in tests/funcional/*.conf; do [[ -e $f ]] && scenarios+=("$f"); done
fi
((${#scenarios[@]} > 0)) || fail "no scenarios found in tests/funcional/"

if pgrep -x nfsu2-player >/dev/null 2>&1; then
    fail "another nfsu2-player is running; close it first (protects your profile)"
fi

overall=0
mkdir -p "$WORKDIR"

for scenario in "${scenarios[@]}"; do
    name=$(basename "$scenario" .conf)
    outdir="$WORKDIR/$STAMP-$name"
    mkdir -p "$outdir"

    # --- parse the scenario (trailing # comments stripped)
    run_timeout=100 skip_movies=0 trace_movies=0 fast_start=0 fast_start_keys=""
    keys=() assert_lines=()
    while IFS= read -r raw; do
        line=${raw%%#*}
        [[ -z ${line//[[:space:]]/} ]] && continue
        kv=${line// /}
        case ${kv%%=*} in
            timeout)         run_timeout=${kv#*=} ;;
            skip_movies)     skip_movies=${kv#*=} ;;
            trace_movies)    trace_movies=${kv#*=} ;;
            fast_start)      fast_start=${kv#*=} ;;
            fast_start_keys) fast_start_keys=${kv#*=} ;;
            key)             keys+=("${kv#key=}") ;;
        esac
        read -ra tok <<< "$line"
        if [[ ${tok[0]:-} == assert ]]; then
            rest=${line#assert}
            rest=${rest#"${rest%%[![:space:]]*}"}
            rest=${rest%"${rest##*[![:space:]]}"}
            assert_lines+=("$rest")
        fi
    done < "$scenario"

    key_script=$(IFS=,; echo "${keys[*]:-}")

    # --- controlled config: no remaps, no pad, no network, no captures
    {
        echo "language = Spanish"
        echo "game_root = $game_root"
        echo "no_network = 1"
        echo "gamepad = 0"
        echo "log_keys = 1"
        echo "telemetry = 1"
        [[ $skip_movies == 1 ]] && echo "skip_movies = 1"
    } > "$outdir/test.conf"

    # --- run
    echo "== run $STAMP-$name (timeout=${run_timeout}s) =="
    rm -f work/action.log
    pkill -f "Xvfb :$DISPLAY_NO" 2>/dev/null
    (Xvfb ":$DISPLAY_NO" -screen 0 1280x720x24 -nolisten tcp >/dev/null 2>&1 &)
    sleep 2

    movie_env=()
    [[ $trace_movies == 1 ]] && movie_env+=(NFSU2_MOVIE_TRACE=1)
    fast_env=()
    [[ $fast_start == 1 ]] && fast_env+=(NFSU2_FAST_START=1)
    [[ -n $fast_start_keys ]] && fast_env+=(NFSU2_FAST_START_KEYS="$fast_start_keys")
    rc=0
    # Run strictly on the virtual X display: an inherited Wayland display would
    # let SDL/DXVK open the window on the real desktop instead of Xvfb.
    env -u WAYLAND_DISPLAY -u WAYLAND_SOCKET DISPLAY=":$DISPLAY_NO" \
        SDL_VIDEODRIVER=x11 \
        NFSU2_CONFIG="$PWD/$outdir/test.conf" \
        NFSU2_KEY_SCRIPT="$key_script" \
        DXVK_LOG_PATH="$PWD/$outdir" \
        "${movie_env[@]}" "${fast_env[@]}" \
        LD_LIBRARY_PATH="$PWD/build/bin" \
        timeout -s INT "$((run_timeout + 5))" "$PLAYER" > "$outdir/player.log" 2>&1 || rc=$?
    pkill -f "Xvfb :$DISPLAY_NO" 2>/dev/null
    [[ -f work/action.log ]] && cp work/action.log "$outdir/action.log"

    report="$outdir/report.txt"
    {
      echo "== $STAMP-$name =="
      echo "scenario: $scenario"
      echo "git: $(git rev-parse --short HEAD 2>/dev/null)"
      echo "key_script: $key_script"
      echo "fast_start: ${fast_start} keys: ${fast_start_keys:-<default>}"
      echo "exit_code: $rc (expected 124, killed at timeout)"
      echo
      verdict_ok=1
      crash_marker="$(grep -m1 -E 'GuestStop|terminate called|Segmentation fault|core dumped|std::terminate' "$outdir/player.log" 2>/dev/null || true)"
      if [[ $rc -eq 124 && -z $crash_marker ]]; then
          printf "assert %-18s PASS\n" "liveness"
      else
          verdict_ok=0
          note="rc=$rc"
          [[ -n $crash_marker ]] && note="$note; $crash_marker"
          printf "assert %-18s FAIL (%s)\n" "liveness" "$note"
      fi
      for a in "${assert_lines[@]:-}"; do
        [[ -z $a ]] && continue
        read -ra t <<< "$a"
        type=${t[0]:-}; arg=${t[1]:-}
        rest=${a#"$type"}; rest=${rest# }
        if [[ ${#rest} -ge 2 && $rest == \"*\" && $rest == *\" ]]; then
            rest=${rest:1:${#rest}-2}
        fi
        v=SKIP; note=""
        case $type in
            boot) grep -q "Found device" "$outdir/player.log" &&
                  grep -q "Guest scheduler passed" "$outdir/player.log" &&
                  v=PASS || v=FAIL ;;
            movies)
                if [[ $trace_movies == 1 ]]; then
                    v=PASS
                    for m in ealogo THX_logo PSA FMVOpening; do
                        grep -q "Movie read $m.vp6" "$outdir/player.log" || { v=FAIL; note="missing $m"; break; }
                    done
                else
                    note="trace_movies=0"
                fi ;;
            frontend) grep -q "SetActionMap installed 32 actions" "$outdir/player.log" && v=PASS || v=FAIL ;;
            driving)  grep -q "driving=1" "$outdir/player.log" && v=PASS || v=FAIL ;;
            delivered) grep -q "data scan=$arg " "$outdir/action.log" 2>/dev/null && v=PASS || v=FAIL ;;
            state)
                case $arg in
                    01) f=Esc=80 ;; 0f) f=Tab=80 ;; 1c) f=Enter=80 ;; 32) f=M=80 ;;
                    11) f=W=80 ;; 1e) f=A=80 ;; 1f) f=S=80 ;; 20) f=D=80 ;;
                    *) f="" ;;
                esac
                if [[ -n $f ]]; then
                    grep -q " $f" "$outdir/action.log" 2>/dev/null && v=PASS || v=FAIL
                else
                    v=FAIL; note="unknown scan"
                fi ;;
            esc_frontend) grep -q "escst=00000101" "$outdir/action.log" 2>/dev/null && v=PASS || v=FAIL ;;
            held)
                # the LAST press of scan was held >= min ms (buffered-sustained:
                # the correct hold assertion for the driving map, which uses
                # GetDeviceData, not GetDeviceState)
                down_ts=$(grep "data scan=$arg " "$outdir/action.log" 2>/dev/null | grep "data=80" | tail -1 | cut -d' ' -f1)
                if [[ -z $down_ts ]]; then
                    v=FAIL; note="no press logged"
                else
                    up_ts=$(awk -v d="$down_ts" -v scan="$arg" '$1 > d && index($0, "data scan=" scan " ") && /data=00/ {print $1; exit}' "$outdir/action.log")
                    if [[ -z $up_ts ]]; then
                        v=PASS; note="held to end of run"
                    else
                        delta=$((up_ts - down_ts))
                        min_ms=${t[2]:-1500}
                        ((delta >= min_ms)) && v=PASS || { v=FAIL; note="held ${delta}ms < ${min_ms}ms"; }
                    fi
                fi ;;
            log)
                if grep -Fq -- "$rest" "$outdir/player.log" 2>/dev/null ||
                   grep -Fq -- "$rest" "$outdir/action.log" 2>/dev/null; then
                    v=PASS
                else
                    v=FAIL; note="missing text: $rest"
                fi ;;
            action)
                if grep -Fq -- "$rest" "$outdir/action.log" 2>/dev/null; then
                    v=PASS
                else
                    v=FAIL; note="missing action.log text: $rest"
                fi ;;
            player)
                if grep -Fq -- "$rest" "$outdir/player.log" 2>/dev/null; then
                    v=PASS
                else
                    v=FAIL; note="missing player.log text: $rest"
                fi ;;
            *) v=SKIP; note="unknown assert" ;;
        esac
        [[ $v == FAIL ]] && verdict_ok=0
        printf "assert %-18s %s%s\n" "$type $arg" "$v" "${note:+ ($note)}"
      done
      echo
      echo "known-gap: overlay de frontend (M/Esc/Tab en free roam) sin asercion — ola de pantallas"
      echo "verdict: $([[ $verdict_ok == 1 ]] && echo PASS || echo FAIL)"
    } > "$report"
    cat "$report"
    grep -q "^verdict: PASS" "$report" || overall=1
done

exit $overall
