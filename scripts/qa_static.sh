#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Static QA gate for repository hygiene ().
# Fast, read-only checks that do not require game assets or a compiler.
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

# 1. Forbidden generated / isolation paths must never be tracked.
tracked_forbidden="$(git ls-files | grep -E '^(gen|work|build|scratch)/' || true)"
if [[ -n $tracked_forbidden ]]; then
    fail "tracked files under gen/, work/, build/ or scratch/:"
    echo "$tracked_forbidden" | sed 's/^/  /' >&2
else
    pass "no tracked files under gen/, work/, build/ or scratch/"
fi

# Candidate files = tracked + untracked non-ignored (so new sources are checked
# before their first commit; gen/, work/, build/ and scratch/ stay ignored).
mapfile -t candidate_sources < <(git ls-files --cached --others --exclude-standard)
missing_spdx=()
for file in "${candidate_sources[@]}"; do
    case "$file" in
        *.c | *.cpp | *.h | *.hpp | *.inc | *.sh | *.py) ;;
        *) continue ;;
    esac
    head -n 5 "$file" 2>/dev/null | grep -q 'SPDX-License-Identifier: MIT' ||
        missing_spdx+=("$file")
done
if ((${#missing_spdx[@]} > 0)); then
    fail "source files without SPDX-License-Identifier: MIT:"
    printf '  %s\n' "${missing_spdx[@]}" >&2
else
    pass "SPDX header present on all source files"
fi

# 3. Isolation directories and root logs must be clean.
if [[ -d scratch ]] && [[ -n $(find scratch -mindepth 1 -print -quit 2>/dev/null) ]]; then
    fail "scratch/ is not empty (isolated milestone content must be removed on close)"
else
    pass "scratch/ is empty or absent"
fi
root_logs="$(find . -maxdepth 1 -type f -name '*.log' -print 2>/dev/null)"
if [[ -n $root_logs ]]; then
    fail "loose logs in the repository root:"
    echo "$root_logs" | sed 's/^/  /' >&2
else
    pass "no loose *.log in repository root"
fi

# 4. Generated/isolation paths remain ignored by git.
ignore_failures=0
for path in gen/recomp_0000.c work/hunt-teclado/EXPERIMENTS.md build/x scratch/x; do
    if git check-ignore -q "$path"; then
        :
    else
        fail "$path is not ignored by git"
        ignore_failures=$((ignore_failures + 1))
    fi
done
((ignore_failures == 0)) && pass "gen/, work/, build/ and scratch/ patterns are ignored"

# 5. No oversized candidate files (guards against re-adding lifted code).
big=()
for file in "${candidate_sources[@]}"; do
    [[ -f $file ]] || continue
    size=$(stat -c %s "$file" 2>/dev/null || echo 0)
    if ((size > 1048576)); then
        big+=("$file ($size bytes)")
    fi
done
if ((${#big[@]} > 0)); then
    fail "non-ignored files larger than 1 MiB:"
    printf '  %s\n' "${big[@]}" >&2
else
    pass "no non-ignored file larger than 1 MiB"
fi

# 6. Required planning / contract documents exist.
required_docs=(
    README.md
    README.md
    docs/ARCHITECTURE.md
    docs/CARTRIDGE.md
    docs/ROADMAP.md
    docs/ROADMAP.md
    docs/ARCHITECTURE.md
    docs/ROADMAP.md
)
for doc in "${required_docs[@]}"; do
    [[ -f $doc ]] || fail "missing required document: $doc"
done
pass "required documents present"

if ((failures > 0)); then
    echo "qa_static: $failures check(s) failed" >&2
    exit 1
fi
echo "qa_static: all checks passed"
