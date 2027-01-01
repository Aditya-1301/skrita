#!/usr/bin/env python3
"""Exercise the launcher with fake Podman; never connect to a display."""
import json
import os
from pathlib import Path
import socket
import subprocess
import tempfile

launcher = Path(__file__).resolve().with_name('run-container.sh')
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    bindir = root / 'bin'
    bindir.mkdir()
    podman = bindir / 'podman'
    podman.write_text('''#!/usr/bin/python3
import json, os, sys
with open(os.environ['CALLS'], 'a') as f: f.write(json.dumps(sys.argv[1:]) + '\\n')
if sys.argv[1:3] == ['image', 'exists']:
    if sys.argv[3] == 'localhost/skrita-sprint1-wayland' and os.environ.get('NO_WAYLAND'): sys.exit(1)
    sys.exit(int(os.environ.get('NO_IMAGE', '0')))
''')
    podman.chmod(0o755)
    auth = root / 'auth file'
    auth.write_text('secret')
    profile, artwork = root / 'profile', root / 'art work'
    artwork.mkdir()
    drawing = artwork / 'a $(touch injected).kra'
    drawing.write_text('art')
    calls = root / 'calls'
    env = dict(os.environ, PATH=str(bindir) + ':' + os.environ['PATH'], HOME=str(root),
               WAYLAND_DISPLAY='', SKRITA_DISPLAY_BACKEND='auto', DISPLAY=':99', XAUTHORITY=str(auth), SKRITA_PROFILE=str(profile),
               SKRITA_ARTWORK=str(artwork), CALLS=str(calls))
    def run(*args, **changes):
        calls.unlink(missing_ok=True)
        return subprocess.run([str(launcher), *map(str, args)], env=dict(env, **changes), text=True, capture_output=True)
    plugin = root / 'plugin.so'
    plugin.write_text('plugin')
    env['SKRITA_PLUGIN'] = str(plugin)
    env.pop('SKRITA_TRANSFORM_PLUGIN', None)
    env['SKRITA_UI_LIBRARY'] = str(root / 'test-ui.so')
    assert 'SKRITA_TRANSFORM_PLUGIN' in run(drawing).stderr
    transform = root / 'kritatooltransform.so'
    transform.write_text('transform plugin')
    assert 'SKRITA_UI_LIBRARY' in run(drawing).stderr
    Path(env['SKRITA_UI_LIBRARY']).write_text('library')
    result = run(drawing)
    assert result.returncode == 0, result.stderr
    commands = [json.loads(line) for line in calls.read_text().splitlines()]
    command = commands[-1]
    assert f'{transform}:/opt/skrita/lib/x86_64-linux-gnu/kritaplugins/kritatooltransform.so:ro' in command
    assert '--nosplash' in command
    assert command[-1] == '/skrita/artwork/' + drawing.name
    assert f'{profile}:/skrita/profile:rw' in command
    assert f'{artwork}:/skrita/artwork:rw' in command
    assert f'{auth}:/run/skrita-Xauthority:ro' in command
    assert profile.is_dir() and not (root / 'injected').exists()
    assert run(NO_IMAGE='1').returncode != 0
    assert 'image' in run(NO_IMAGE='1').stderr
    assert 'SKRITA_WORKSPACE=1' in command and 'QT_QPA_PLATFORM=xcb' in command
    assert any('skrita.action:ro' in arg for arg in command)
    assert 'SKRITA_PLUGIN' in run(SKRITA_PLUGIN=str(root / 'missing')).stderr
    assert run(drawing).returncode == 0
    command = json.loads(calls.read_text().splitlines()[-1])
    assert f'{plugin}:/opt/skrita/lib/x86_64-linux-gnu/kritaplugins/kritaskrita.so:ro' in command
    ui = root / 'native ui.so'
    assert run(SKRITA_UI_LIBRARY=str(ui)).returncode != 0
    ui.write_text('test library')
    assert run(SKRITA_UI_LIBRARY=str(ui)).returncode == 0
    mounted = json.loads(calls.read_text().splitlines()[-1])
    assert f'{ui}:/opt/skrita/lib/x86_64-linux-gnu/libkritaui.so.20.0.0:ro' in mounted
    outside = root / 'outside.kra'
    outside.write_text('outside')
    (artwork / 'link.kra').symlink_to(outside)
    assert run(outside).returncode != 0
    assert run(artwork / 'link.kra').returncode != 0
    assert run(SKRITA_PROFILE=str(artwork)).returncode != 0
    assert run(SKRITA_PROFILE=str(artwork / 'nested')).returncode != 0
    assert run(SKRITA_ARTWORK=str(root)).returncode != 0
    assert '--hostname' in command and 'PYTHONPATH=/skrita/profile/resources/pykrita' in command
    assert run('--resource-location=/tmp').returncode != 0
    assert run(DISPLAY='').returncode != 0
    assert run(XAUTHORITY=str(root / 'missing')).returncode != 0
    with socket.socket(socket.AF_UNIX) as server:
        display = root / 'wayland-test'
        server.bind(str(display))
        assert run(WAYLAND_DISPLAY=display.name, XDG_RUNTIME_DIR=str(root), DISPLAY='', XAUTHORITY='').returncode == 0
        args = json.loads(calls.read_text().splitlines()[-1])
        assert 'localhost/skrita-sprint1-wayland' in args
        assert 'QT_QPA_PLATFORM=wayland' in args and 'KRITA_QPA_PLATFORM_OVERRIDE=wayland' in args
        assert f'{display}:/run/skrita-wayland:ro' in args and 'WAYLAND_DISPLAY=/run/skrita-wayland' in args
        assert not any(a.startswith(('DISPLAY=', 'XAUTHORITY=', '/tmp/.X11-unix')) for a in args)
        for overrides in (dict(NO_WAYLAND='1'), dict(SKRITA_DISPLAY_BACKEND='xcb')):
            assert run(WAYLAND_DISPLAY=str(display), **overrides).returncode == 0
            assert 'QT_QPA_PLATFORM=xcb' in json.loads(calls.read_text().splitlines()[-1])
        assert run(SKRITA_DISPLAY_BACKEND='wayland', WAYLAND_DISPLAY=str(display), NO_WAYLAND='1').returncode != 0
    assert run(SKRITA_DISPLAY_BACKEND='wayland', WAYLAND_DISPLAY=str(auth)).returncode != 0
    assert run(SKRITA_DISPLAY_BACKEND='invalid').returncode != 0
    assert run(PATH=str(root)).returncode != 0
    assert drawing.read_text() == 'art'
print('PASS: fake Podman arguments, persistent mounts, plugin and dependency errors')
