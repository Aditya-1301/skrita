#!/usr/bin/env bash
# Run inside a provisioned native Linux environment. No source changes.
set -euo pipefail
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd -P)
root=${SKRITA_BUILD_ROOT:-"$repo/devtools/skrita/local"}
[[ $root = /* ]] || { echo "SKRITA_BUILD_ROOT must be absolute" >&2; exit 2; }
mkdir -p -- "$root"
cmake -S "$repo" -B "$root/build" -G Ninja \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_INSTALL_PREFIX="$root/install" \
    -DBUILD_WITH_QT6=OFF -DBUILD_TESTING=OFF -DSKRITA_BUILD_WORKSPACE="${SKRITA_BUILD_WORKSPACE:-OFF}"
cmake --build "$root/build" --parallel "${SKRITA_JOBS:-2}"
cmake --install "$root/build"
