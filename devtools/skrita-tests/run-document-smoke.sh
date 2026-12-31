#!/usr/bin/env bash
set -euo pipefail
# Flatpak is the default; an explicitly set prefix selects only its native runner.
umask 077
app=${SKRITA_FLATPAK_ID:-org.kde.krita}
source_dir=$(cd -- "$(dirname -- "$0")" && pwd)
runner=kritarunner
if [[ ${SKRITA_PREFIX+x} ]]; then
  [[ $SKRITA_PREFIX = /* ]] || { echo 'SKRITA_PREFIX must be absolute and nonempty' >&2; exit 2; }
  runner="$SKRITA_PREFIX/bin/kritarunner"
  [[ -f $runner && -x $runner ]] || { echo "Missing executable native runner: $runner" >&2; exit 2; }
  # Match the development launcher's Ubuntu multiarch installation layout.
  libs="$SKRITA_PREFIX/lib:$SKRITA_PREFIX/lib64"
  plugins="$SKRITA_PREFIX/lib/plugins:$SKRITA_PREFIX/lib64/plugins"
  for dir in "$SKRITA_PREFIX"/lib/*-linux-gnu; do
    [[ -d $dir ]] || continue
    libs+=":$dir"
    plugins+=":$dir/plugins"
  done
  launch=(env -i PATH=/usr/bin:/bin LANG=C.UTF-8
    "XDG_DATA_DIRS=$SKRITA_PREFIX/share:/usr/local/share:/usr/share"
    "QT_PLUGIN_PATH=$plugins" "LD_LIBRARY_PATH=$libs" bash)
else
  launch=(flatpak run --unshare=network --nosocket=x11 --nosocket=wayland
    --nosocket=session-bus --nosocket=system-bus --nofilesystem=host
    --nofilesystem=home)
fi
run_dir=$(mktemp -d /tmp/skrita-document-smoke.XXXXXXXX)
trap 'rm -rf -- "$run_dir"' EXIT
cp -- "$source_dir/document_smoke.py" "$run_dir/"
if [[ ! ${SKRITA_PREFIX+x} ]]; then
  launch+=(--filesystem="$run_dir" --command=bash "$app")
fi
"${launch[@]}" --noprofile --norc -c '
    set -eu
    run_dir=$1
    runner=$2
    export HOME="$run_dir/home"
    export XDG_CONFIG_HOME="$run_dir/config" XDG_DATA_HOME="$run_dir/data"
    export XDG_CACHE_HOME="$run_dir/cache" XDG_STATE_HOME="$run_dir/state"
    export XDG_RUNTIME_DIR="$run_dir/runtime" TMPDIR="$run_dir/tmp"
    export XDG_CONFIG_DIRS="$run_dir/config"
    mkdir -p "$HOME" "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_CACHE_HOME" "$XDG_STATE_HOME" "$XDG_RUNTIME_DIR" "$TMPDIR"
    chmod 700 "$XDG_RUNTIME_DIR"
    unset DISPLAY WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS
    export QT_QPA_PLATFORM=offscreen KRITA_QPA_PLATFORM_OVERRIDE=offscreen
    export QT_QPA_PLATFORMTHEME=generic QT_STYLE_OVERRIDE=Fusion QT_QUICK_BACKEND=software
    export PYTHONPATH="$run_dir" PYTHONUNBUFFERED=1
    exec timeout -k 3 120 "$runner" --script document_smoke --function run "$run_dir"
  ' bash "$run_dir" "$runner" > "$run_dir/runner.log" 2>&1 || {
    cat "$run_dir/runner.log" >&2
    exit 1
  }
# kritarunner may return success even if a Python callback fails; require the report.
python3 -I - "$run_dir" <<'PY'
import json
from pathlib import Path
import sys
root = Path(sys.argv[1])
try:
    report = json.loads((root / 'result.json').read_text())
except Exception:
    print((root / 'runner.log').read_text(), file=sys.stderr)
    raise
print(json.dumps(report, indent=2))
if report['status'] != 'passed':
    print((root / 'runner.log').read_text(), file=sys.stderr)
    sys.exit(1)
PY
