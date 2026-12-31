#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Fast UI-only builds against the existing local Sprint 1 SDK and backend.
set -eu
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd -P)
target="$repo/devtools/skrita/local"
mkdir -p "$target"
out=$(mktemp -d "$target/build.XXXXXXXX")
trap 'rm -f -- "$out/kritaskrita.so" "$out/kritatooltransform.so"; rmdir "$out"' EXIT
podman run --rm --network none --security-opt label=disable \
    -v "$repo:/src:ro" -v "$out:/out" -w /build -e SKRITA_JOBS="${SKRITA_JOBS:-6}" \
    localhost/skrita-sprint1-ready python3 /src/devtools/skrita/build-container-plugin.py
mv -f -- "$out/kritatooltransform.so" "$target/kritatooltransform.so"
mv -f -- "$out/kritaskrita.so" "$target/kritaskrita.so"
sha256sum "$target/kritaskrita.so" "$target/kritatooltransform.so"
