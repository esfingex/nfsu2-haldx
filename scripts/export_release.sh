#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build a clean source-only release tarball from tracked files (no git history).
set -euo pipefail
cd "$(dirname "$0")/.."

out_dir="${1:-work/release}"
mkdir -p "$out_dir"

tracked="$(git ls-files)"
forbidden="$(printf '%s\n' "$tracked" | grep -E '^(gen|work|build|scratch)/|guest_(files_platform|network_local|lobby_patch_local)\.inc$' || true)"
if [[ -n $forbidden ]]; then
    echo "error: forbidden tracked files:" >&2
    printf '%s\n' "$forbidden" | sed 's/^/  /' >&2
    exit 1
fi
assets="$(printf '%s\n' "$tracked" | grep -Ei '\.(exe|dll|so|dylib|bin|bun|iso|vp6|raw|log|png|jpg|jpeg|bmp|dds|mad|asf)$' || true)"
if [[ -n $assets ]]; then
    echo "error: tracked game assets or binaries:" >&2
    printf '%s\n' "$assets" | sed 's/^/  /' >&2
    exit 1
fi
if git log --all --name-only --pretty=format: -- gen | sed '/^$/d' | grep -q .; then
    echo "warning: local git history contains gen/; publish this tarball or a fresh repo, not the existing .git history" >&2
fi

scripts/qa_static.sh

stamp="$(date +%Y%m%d-%H%M%S)"
archive="$out_dir/nfsu2-haldx-$stamp.tar.gz"
git archive --format=tar.gz --prefix=nfsu2-haldx/ HEAD > "$archive"
if tar -tzf "$archive" | grep -Eq 'nfsu2-haldx/(gen|work|build|scratch)/|guest_(files_platform|network_local|lobby_patch_local)\.inc$'; then
    echo "error: archive contains forbidden paths" >&2
    rm -f "$archive"
    exit 1
fi
echo "release archive: $archive"
echo "commit: $(git rev-parse HEAD)"
