#!/usr/bin/env bash
set -euo pipefail
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd -P)
image=localhost/skrita-sprint1-ready
wayland_image=localhost/skrita-sprint1-wayland
plugin_target=/opt/skrita/lib/x86_64-linux-gnu/kritaplugins/kritaskrita.so
profile=${SKRITA_PROFILE:-"${XDG_DATA_HOME:-$HOME/.local/share}/skrita-container/profile"}
artwork=${SKRITA_ARTWORK:-"${XDG_DATA_HOME:-$HOME/.local/share}/skrita-container/artwork"}
plugin=${SKRITA_PLUGIN:-"$repo/devtools/skrita/local/kritaskrita.so"}
transform_plugin=${SKRITA_TRANSFORM_PLUGIN:-"${plugin%/*}/kritatooltransform.so"}
ui_library=${SKRITA_UI_LIBRARY:-"$repo/devtools/skrita/local/libkritaui.so.20.0.0"}
fail() { printf 'Skrita: %s\n' "$*" >&2; exit 2; }
command -v podman >/dev/null || fail 'podman is required'
backend=${SKRITA_DISPLAY_BACKEND:-auto}
wayland=${WAYLAND_DISPLAY:-}
if [[ -n $wayland && $wayland != /* ]]; then
    if [[ -n ${XDG_RUNTIME_DIR:-} ]]; then wayland=$XDG_RUNTIME_DIR/$wayland; else wayland=; fi
fi
if [[ $backend == auto ]]; then
    backend=xcb
    if [[ -S $wayland ]] && podman image exists "$wayland_image"; then
        backend=wayland
    fi
fi
case $backend in
    wayland)
        image=$wayland_image
        [[ -S $wayland ]] || fail 'WAYLAND_DISPLAY must identify a Wayland socket'
        socket=$wayland
        display_args=(--volume "$socket:/run/skrita-wayland:ro" --env WAYLAND_DISPLAY=/run/skrita-wayland)
        ;;
    xcb)
        [[ -n ${DISPLAY:-} ]] || fail 'DISPLAY is required for X11/Xwayland'
        socket=${XAUTHORITY:-"$HOME/.Xauthority"}
        [[ -f $socket && -r $socket ]] || fail 'XAUTHORITY must point to a readable X11 authorization file'
        [[ -d /tmp/.X11-unix ]] || fail 'X11 socket directory /tmp/.X11-unix is missing'
        display_args=(--env "DISPLAY=$DISPLAY" --env XAUTHORITY=/run/skrita-Xauthority
                      --volume "$socket:/run/skrita-Xauthority:ro" --volume /tmp/.X11-unix:/tmp/.X11-unix:ro)
        ;;
    *) fail 'SKRITA_DISPLAY_BACKEND must be auto, wayland or xcb' ;;
esac
podman image exists "$image" || fail "image $image is missing; build or load it first"
for path in "$profile" "$artwork" "$socket" "$repo"; do
    [[ $path = /* && $path != *:* && $path != *$'\n'* ]] || fail 'mount paths must be absolute and cannot contain colons or newlines'
done
[[ $plugin = /* && $plugin != *:* && $plugin != *$'\n'* && -f $plugin && -r $plugin ]] || fail "Missing Skrita plugin at $plugin. Set SKRITA_PLUGIN to an absolute path to a readable build."
umask 077
mkdir -p -- "$profile" "$artwork"
profile=$(cd -- "$profile" && pwd -P)
artwork=$(cd -- "$artwork" && pwd -P)
home=$(cd -- "$HOME" && pwd -P)
[[ $profile != / && $profile != "$home" && $artwork != / && $artwork != "$home" ]] || fail 'use dedicated profile and artwork directories'
for path in "$profile" "$artwork"; do [[ $path != *:* && $path != *$'\n'* ]] || fail 'resolved mount paths cannot contain colons or newlines'; done
args=()
for file in "$@"; do
    [[ $file != -* ]] || fail 'arguments must be artwork file paths, not options'
    resolved=$(realpath -e -- "$file") || fail "artwork file does not exist: $file"
    [[ -f $resolved && $resolved == "$artwork/"* ]] || fail "file must be inside SKRITA_ARTWORK: $file"
    args+=("/skrita/artwork/${resolved#"$artwork/"}")
done
[[ $profile != "$artwork" && $profile != "$artwork/"* && $artwork != "$profile/"* ]] || fail 'profile and artwork directories must be separate'
cmd=(podman run --rm --network none --security-opt label=disable --userns=keep-id
    --env PYTHONPATH=/skrita/profile/resources/pykrita --env SKRITA_WORKSPACE=1 --env "QT_QPA_PLATFORM=$backend" --env "KRITA_QPA_PLATFORM_OVERRIDE=$backend"
    "${display_args[@]}"
    --hostname "$(hostname)" --workdir /skrita/artwork
    --volume "$repo/plugins/extensions/skrita/skrita.action:/opt/skrita/share/krita/actions/skrita.action:ro"
    --env SKRITA_PREFIX=/opt/skrita --env SKRITA_PROFILE=/skrita/profile
    --volume "$profile:/skrita/profile:rw" --volume "$artwork:/skrita/artwork:rw"
    --volume "$repo/devtools/skrita/launch.sh:/run/skrita-launch.sh:ro")
cmd+=(--volume "$plugin:$plugin_target:ro")
[[ $transform_plugin = /* && $transform_plugin != *:* && $transform_plugin != *$'\n'* && -f $transform_plugin && -r $transform_plugin ]] ||
    fail 'Rebuild the Skrita plugins together or set SKRITA_TRANSFORM_PLUGIN to the matching transform module'
cmd+=(--volume "$transform_plugin:${plugin_target%/*}/kritatooltransform.so:ro")
[[ $ui_library = /* && $ui_library != *:* && $ui_library != *$'\n'* && -f $ui_library && -r $ui_library ]] ||
    fail 'SKRITA_UI_LIBRARY must point to a readable, matching native library'
cmd+=(--volume "$ui_library:/opt/skrita/lib/x86_64-linux-gnu/libkritaui.so.20.0.0:ro")
for device in /dev/dri/renderD*; do
    [[ ! -e $device ]] || cmd+=(--device "$device")
done
cmd+=(--entrypoint /bin/bash "$image" /run/skrita-launch.sh --nosplash)
exec "${cmd[@]}" "${args[@]}"
