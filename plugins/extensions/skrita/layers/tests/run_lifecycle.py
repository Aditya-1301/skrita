# SPDX-License-Identifier: GPL-2.0-or-later
"""Run asynchronous first-paint, delayed-start and file-argument layer checks."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

if not Path('/run/.containerenv').exists():
    raise SystemExit('Run only inside the isolated layer test container, with /src mounted read-only.')

tests = Path(__file__).resolve().parent
result_root = Path('/layers-result')
result_root.mkdir(exist_ok=True)
output = Path(tempfile.mkdtemp(prefix='lifecycle-', dir=result_root))
summary = {}
for case in ('first-paint', 'delayed', 'argument'):
    root = output / case
    profile = root / 'profile'
    plugins = profile / 'resources/pykrita'
    (plugins / 'layerlifecycle').mkdir(parents=True)
    shutil.copyfile(tests / 'lifecycle.py', plugins / 'layerlifecycle/__init__.py')
    (plugins / 'kritapykrita_layerlifecycle.desktop').write_text(
        '[Desktop Entry]\nType=Service\nServiceTypes=Krita/PythonPlugin\nX-KDE-Library=layerlifecycle\n'
        'X-Python-2-Compatible=false\nName=Private layer lifecycle test\n')
    (profile / 'config').mkdir()
    (profile / 'config/kritarc').write_text('[General]\nOpenGLRenderer=none\nUseOpenGL=false\nShowSessionManager=false\n[python]\nenable_layerlifecycle=true\n')
    (profile / 'config/pykritarc').write_text('[python]\nenable_layerlifecycle=true\n')
    env = dict(os.environ, DISPLAY=':95', SKRITA_PREFIX='/opt/skrita', SKRITA_PROFILE=str(profile),
               SKRITA_WORKSPACE='1', QT_QPA_PLATFORM='xcb', KRITA_QPA_PLATFORM_OVERRIDE='xcb',
               QT_STYLE_OVERRIDE='Fusion', QT_QUICK_BACKEND='software', QT_QPA_PLATFORMTHEME='generic',
               PYTHONPATH=str(plugins), SKRITA_LAYER_OUTPUT=str(root), SKRITA_LAYER_TIMING=case)
    for key in ('WAYLAND_DISPLAY', 'DBUS_SESSION_BUS_ADDRESS', 'DBUS_SYSTEM_BUS_ADDRESS'):
        env.pop(key, None)
    args = []
    if case == 'argument':
        drawing = output / 'first-paint/single.kra'
        env['SKRITA_LAYER_DOCUMENT'] = str(drawing)
        env['SKRITA_LAYER_DIGEST'] = (drawing.parent / 'digest').read_text()
        args = [str(drawing)]
    if Path('/tmp/.X11-unix/X95').exists():
        raise SystemExit('Refusing to reuse an existing X display; use a fresh test container.')
    with open(root / 'xvfb.log', 'w') as xvfb_log:
        xvfb = subprocess.Popen(['Xvfb', ':95', '-screen', '0', '1440x1000x24', '-nolisten', 'tcp'], stdout=xvfb_log, stderr=subprocess.STDOUT)
        try:
            for _ in range(50):
                if Path('/tmp/.X11-unix/X95').exists():
                    break
                if xvfb.poll() is not None:
                    raise RuntimeError('Private Xvfb exited')
                time.sleep(.1)
            with open(root / 'app.log', 'w') as app_log:
                result = subprocess.run(['timeout', '-k', '3', '180', '/bin/bash', '/src/devtools/skrita/launch.sh', '--nosplash', *args],
                                        env=env, stdout=app_log, stderr=subprocess.STDOUT)
            report = root / 'result.json'
            data = json.loads(report.read_text()) if report.exists() else dict(status='missing')
            summary[case] = dict(exit=result.returncode, report=str(report), **data)
            (output / 'summary.json').write_text(json.dumps(summary, indent=2))
            print(case, 'exit', result.returncode, 'status', data['status'], 'report', report, flush=True)
            if result.returncode != 0 or data['status'] != 'passed':
                print((root / 'app.log').read_text()[-6000:])
                raise SystemExit(1)
        finally:
            xvfb.terminate()
            xvfb.wait()
print('LIFECYCLE PASSED', sum(len(case['checks']) for case in summary.values()), output / 'summary.json', flush=True)
