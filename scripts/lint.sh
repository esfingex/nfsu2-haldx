#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Static lint and generated-HLE drift gate for nfsu2-haldx.
set -uo pipefail

cd "$(dirname "$0")/.." || exit 1
failures=0

fail() {
    echo "FAIL: $*" >&2
    failures=$((failures + 1))
}

pass() {
    echo "ok: $*"
}

if command -v clang-format >/dev/null 2>&1; then
    if clang-format --dry-run --Werror runtime/guest_hle_generated.inc tests/test_generated_hle.cpp \
            runtime/guest_bridge_arena.h tests/test_bridge_arena.cpp \
            runtime/thunk_code_guard.h tests/test_thunk_guard.cpp tests/test_thunk_cache.cpp; then
        pass "clang-format clean (generated HLE, bridge arena, thunk guard + standalone tests)"
    else
        fail "clang-format violations (run clang-format -i on the generated HLE and standalone test files)"
    fi
else
    echo "note: clang-format not installed; skipped format check"
fi

shell_syntax_ok=1
for script in scripts/*.sh; do
    bash -n "$script" || shell_syntax_ok=0
done
if ((shell_syntax_ok)); then
    pass "shell syntax (bash -n)"
else
    fail "shell syntax errors in scripts/*.sh"
fi

if command -v shellcheck >/dev/null 2>&1; then
    if shellcheck scripts/*.sh; then
        pass "shellcheck"
    else
        fail "shellcheck reported issues"
    fi
else
    echo "note: shellcheck not installed; skipped locally"
fi

forge="${HALD_X_FORGE:-../haldx/crates/haldx-tools/target/release/haldx-forge}"
if [[ -f runtime/guest_hle_generated.inc && -d work/forge && -x "$forge" ]]; then
    if "$forge" fix --project . --index work/forge >/dev/null; then
        if diff -u runtime/guest_hle_generated.inc work/forge/generated/guest_hle_generated.inc; then
            pass "Forge generated HLE include matches runtime/guest_hle_generated.inc"
        else
            fail "generated HLE drift: re-run $forge fix --project . --apply"
        fi
    else
        fail "haldx-forge fix dry-run failed"
    fi
else
    echo "note: work/forge index or haldx-forge binary absent; skipped generated-HLE drift check"
fi

if ((failures > 0)); then
    echo "lint: $failures check(s) failed" >&2
    exit 1
fi
echo "lint: all checks passed"
