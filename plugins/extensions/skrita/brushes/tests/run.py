#!/usr/bin/env python3
"""Run real brush UI regressions in a new offline Podman/Xvfb container."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def inside():
    root = Path('/results')
    profile = Path(tempfile.mkdtemp(prefix='brush-profile-', dir='/tmp'))
    plugins = profile / 'resources/pykrita'
    package = plugins / 'brushregression'
    package.mkdir(parents=True)
    source = Path('/src/plugins/extensions/skrita/brushes/tests/probe.py')
    (package / '__init__.py').write_bytes(source.read_bytes())
    (plugins / 'kritapykrita_brushregression.desktop').write_text(
        '[Desktop Entry]\nType=Service\nServiceTypes=Krita/PythonPlugin\n'
        'X-KDE-Library=brushregression\nX-Python-2-Compatible=false\n'
        'Name=Disposable brush regression\n')
    (profile / 'config').mkdir()
    config = ('[General]\nOpenGLRenderer=none\nUseOpenGL=false\n'
              'ShowSessionManager=false\n[python]\nenable_brushregression=true\n')
    for name in ('kritarc', 'pykritarc'):
        (profile / 'config' / name).write_text(config)
    env = dict(os.environ, SKRITA_WORKSPACE='1', SKRITA_PREFIX='/opt/skrita',
               SKRITA_PROFILE=str(profile), SKRITA_TEST_OUTPUT=str(root),
               PYTHONPATH=str(plugins), QT_QPA_PLATFORM='xcb',
               KRITA_QPA_PLATFORM_OVERRIDE='xcb', QT_STYLE_OVERRIDE='Fusion',
               QT_QUICK_BACKEND='software', QT_QPA_PLATFORMTHEME='generic')
    for name in ('DISPLAY', 'WAYLAND_DISPLAY', 'XAUTHORITY',
                 'DBUS_SESSION_BUS_ADDRESS', 'DBUS_SYSTEM_BUS_ADDRESS'):
        env.pop(name, None)
    summary = {'passed': False, 'phases': []}
    for phase in ('library', 'restart', 'removed'):
        env['SKRITA_TEST_PHASE'] = phase
        with (root / (phase + '.log')).open('w') as log:
            result = subprocess.run(
                ['timeout', '-k', '5', '150', 'xvfb-run', '-a', '-s',
                 '-screen 0 1440x1000x24 -nolisten tcp',
                 '/src/devtools/skrita/launch.sh', '--nosplash'],
                env=env, stdout=log, stderr=subprocess.STDOUT)
        report = root / (phase + '.json')
        data = json.loads(report.read_text()) if report.exists() else {
            'passed': False, 'error': 'No report: see phase log (startup failure or timeout)'}
        summary['phases'].append(dict(phase=phase, exit_code=result.returncode, **data))
        if result.returncode != 0 or not data.get('passed'):
            break
    summary['passed'] = len(summary['phases']) == 3 and all(
        p['passed'] and p['exit_code'] == 0 for p in summary['phases'])
    (root / 'report.json').write_text(json.dumps(summary, indent=2))
    print(json.dumps(summary, indent=2), flush=True)
    return 0 if summary['passed'] else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--module', type=Path, default=Path(__file__).resolve().parents[5] / 'devtools/skrita/local/kritaskrita.so')
    parser.add_argument('--image', default='localhost/skrita-sprint1-ready')
    parser.add_argument('--output', type=Path, help='New output directory; defaults to a temporary directory')
    args = parser.parse_args()
    repo = Path(__file__).resolve().parents[5]
    module = args.module.resolve(strict=True)
    actions = repo / 'plugins/extensions/skrita/skrita.action'
    output = args.output.resolve() if args.output else Path(tempfile.mkdtemp(prefix='skrita-brush-regression-'))
    if args.output:
        output.mkdir(parents=True, exist_ok=False)
    image = subprocess.check_output(['podman', 'image', 'inspect', args.image, '--format', '{{.Id}}'], text=True).strip()
    manifest = {'image': args.image, 'image_id': image, 'module': str(module),
                'module_sha256': digest(module), 'action_sha256': digest(actions),
                'checkout': str(repo), 'source_sha256': {
                    str(p.relative_to(repo)): digest(p) for p in
                    (Path(__file__).resolve(), Path(__file__).resolve().with_name('probe.py'),
                     repo / 'devtools/skrita/launch.sh')},
                'isolation': 'offline new container; read-only checkout/module/actions; private Xvfb and disposable profile'}
    (output / 'manifest.json').write_text(json.dumps(manifest, indent=2))
    command = ['podman', 'run', '--rm', '--network=none', '--pull=never', '--read-only',
               '--security-opt=label=disable', '--cap-drop=ALL',
               '--tmpfs=/tmp:rw,exec,mode=1777', '--tmpfs=/run:rw,mode=755',
               '-v', str(repo) + ':/src:ro', '-v', str(output) + ':/results:rw',
               '-v', str(module) + ':/opt/skrita/lib/x86_64-linux-gnu/kritaplugins/kritaskrita.so:ro',
               '-v', str(actions) + ':/opt/skrita/share/krita/actions/skrita.action:ro',
               '--entrypoint=python3', args.image,
               '/src/plugins/extensions/skrita/brushes/tests/run.py', '--inside']
    print('Evidence: ' + str(output), flush=True)
    result = subprocess.run(command)
    manifest['module_sha256_after'] = digest(module)
    manifest['action_sha256_after'] = digest(actions)
    unchanged = (manifest['module_sha256_after'] == manifest['module_sha256']
                 and manifest['action_sha256_after'] == manifest['action_sha256'])
    manifest['inputs_unchanged'] = unchanged
    (output / 'manifest.json').write_text(json.dumps(manifest, indent=2))
    if not unchanged:
        print('FAIL: module or action file changed during the run', flush=True)
    return result.returncode if unchanged else 1


if __name__ == '__main__':
    import sys
    raise SystemExit(inside() if sys.argv[1:] == ['--inside'] else main())
