#!/usr/bin/env bash
# Private development profile; does not rename or patch upstream Krita.
set -euo pipefail
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd -P)
prefix=${SKRITA_PREFIX:-"$repo/devtools/skrita/local/install"}
profile=${SKRITA_PROFILE:-"$repo/devtools/skrita/local/profile"}
[[ $prefix = /* && $profile = /* ]] || { echo "SKRITA_PREFIX and SKRITA_PROFILE must be absolute paths" >&2; exit 2; }
[[ -x $prefix/bin/krita ]] || { echo "Install a native build at $prefix (missing bin/krita)" >&2; exit 2; }
# A private HOME is essential: upstream's single-instance key includes HOME.
# Reject flags that could override the resource isolation after our arguments.
for arg in "$@"; do
    case $arg in --resource-location|--resource-location=*) echo "Resource overrides are managed by this launcher" >&2; exit 2;; esac
done
umask 077
mkdir -p -- "$profile"
profile=$(cd -- "$profile" && pwd -P)
[[ $profile != / && $profile != "${HOME:-/}" ]] || { echo "Use a dedicated profile directory" >&2; exit 2; }
for dir in home config data cache state runtime tmp resources; do mkdir -p -- "$profile/$dir"; done
chmod 700 -- "$profile/runtime"
export HOME="$profile/home"
export XDG_CONFIG_HOME="$profile/config" XDG_DATA_HOME="$profile/data"
export XDG_CACHE_HOME="$profile/cache" XDG_STATE_HOME="$profile/state"
export XDG_RUNTIME_DIR="$profile/runtime" TMPDIR="$profile/tmp"
# Do not inherit stock Krita's resource, config or plugin search paths.
export XDG_CONFIG_DIRS="$profile/config"
export XDG_DATA_DIRS="$prefix/share:/usr/local/share:/usr/share"
# Include distro multiarch layouts without requiring a compiler at launch time.
shopt -s nullglob
libdirs=("$prefix/lib" "$prefix/lib64" "$prefix"/lib/*-linux-gnu)
plugin_dirs=() qml_dirs=() style_dirs=()
for dir in "${libdirs[@]}"; do
    plugin_dirs+=("$dir/plugins")
    qml_dirs+=("$dir/qml")
    style_dirs+=("$dir/qml/QtQuick/Controls.2")
done
join_paths() { local IFS=:; printf '%s' "$*"; }
export QT_PLUGIN_PATH="$(join_paths "${plugin_dirs[@]}")"
export QML2_IMPORT_PATH="$(join_paths "${qml_dirs[@]}")"
export QML_IMPORT_PATH="$QML2_IMPORT_PATH"
export QT_QUICK_CONTROLS_STYLE_PATH="$(join_paths "${style_dirs[@]}")"
unset KRITA_RESOURCE_PATH KRITA_PLUGIN_PATH EXTRA_RESOURCE_DIRS KIS_TEST_PREFIX_PATH
unset QT_QPA_PLATFORM_PLUGIN_PATH
export PATH="$prefix/bin:$PATH"
export LD_LIBRARY_PATH="$(join_paths "${libdirs[@]}")"
exec "$prefix/bin/krita" --resource-location "$profile/resources" "$@"
