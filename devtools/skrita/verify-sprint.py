#!/usr/bin/env python3
"""Run offline, display-isolated Skrita checks on a single artifact set."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

repo = Path(__file__).resolve().parents[2]
tools = repo / 'devtools/skrita'
extension = repo / 'plugins/extensions/skrita'
image = 'localhost/skrita-sprint1-ready'
lib = '/opt/skrita/lib/x86_64-linux-gnu'
cases = ['shell', 'corrupt', 'cli', 'canvas', 'brushes', 'properties', 'layers', 'lifecycle',
         'input', 'document', 'groups', 'extras', 'speed', 'workflow', 'export', 'identity', 'formats', 'scale150', 'scale200']


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def inside(case):
    if not Path('/run/.containerenv').exists():
        sys.exit('Internal mode requires a disposable Podman container')
    out = Path('/out')
    if case == 'input':
        subprocess.run(['python3', tools / 'test-palette-input.py', repo], check=True)
        return
    if case == 'document':
        subprocess.run(['bash', repo / 'devtools/skrita-tests/run-document-smoke.sh'], check=True)
        return
    if case == 'brushes':
        Path('/results').symlink_to(out)
        subprocess.run(['python3', extension / 'brushes/tests/run.py', '--inside'], check=True)
        return
    if case in ('layers', 'lifecycle'):
        Path('/layers-result').symlink_to(out)
        os.environ['SKRITA_PRODUCTION_PROBE'] = '1'
        script = 'run_runtime.py' if case == 'layers' else 'run_lifecycle.py'
        subprocess.run(['python3', extension / 'layers/tests' / script], check=True)
        return
    if case == 'properties':
        Path('/brush-properties-result').symlink_to(out)
    shell = case in ('shell', 'corrupt', 'cli', 'scale150', 'scale200')
    source = tools / ('test-shell-continuity.py' if shell else
                      'test-canvas-tools.py' if case == 'canvas' else 'sprint-probe.py')
    phases = {'workflow': ['write', 'read'], 'identity': ['seed', 'identity']}
    for phase in phases.get(case, [case]):
        profile = Path('/tmp/profile')
        plugins = profile / 'resources/pykrita'
        package = plugins / 'sprintprobe'
        package.mkdir(parents=True, exist_ok=True)
        (package / '__init__.py').write_bytes(source.read_bytes())
        (plugins / 'kritapykrita_sprintprobe.desktop').write_text(
            '[Desktop Entry]\nType=Service\nServiceTypes=Krita/PythonPlugin\n'
            'X-KDE-Library=sprintprobe\nX-Python-2-Compatible=false\nName=Sprint probe\n')
        config = profile / 'config'
        if not config.exists():
            config.mkdir()
            for name in ('kritarc', 'pykritarc'):
                (config / name).write_text('[General]\nUseOpenGL=false\nOpenGLRenderer=none\n'
                                           'ShowSessionManager=false\n[python]\nenable_sprintprobe=true\n')
        if case == 'corrupt':
            (config / 'krita').mkdir()
            (config / 'krita/skrita-workspace.ini').write_text(
                '[normal]\nwindow1\\active=true\nwindow1\\state=@ByteArray(corrupt)\n'
                '[overlays]\nlayers\\geometry=@Rect(99999 99999 -8 -8)\n')
        env = dict(os.environ, SKRITA_PROFILE=str(profile), PYTHONPATH=str(plugins),
                   SKRITA_TEST_OUTPUT='/out', SKRITA_CANVAS_TEST_OUTPUT='/out',
                   SKRITA_PHASE=phase, QT_QPA_PLATFORM='xcb', KRITA_QPA_PLATFORM_OVERRIDE='xcb',
                   QT_QUICK_BACKEND='software', SKRITA_WORKSPACE='1')
        scale = {'scale150': 1.5, 'scale200': 2}.get(case, 1)
        if case.startswith('scale'):
            env['QT_SCALE_FACTOR'] = str(scale)
        args = []
        if case == 'cli':
            fixture = Path('/tmp/start.ppm')
            fixture.write_bytes(b'P6\n64 64\n255\n' + bytes([50, 80, 110])*4096)
            env['SKRITA_TEST_DOCUMENT_START'] = str(fixture)
            args.append(str(fixture))
        subprocess.run(['timeout', '-k', '5', '270', 'xvfb-run', '-a', '-s',
                        f'-screen 0 {int(1600*scale)}x{int(1050*scale)}x24 -nolisten tcp', tools / 'launch.sh',
                        '--nosplash', *args], env=env, check=True)
        if shell or case == 'canvas':
            checks = json.loads((out / 'checks.json').read_text())
            if not checks or not all(item['passed'] for item in checks):
                sys.exit('Failed assertions')
        elif case == 'properties':
            if not json.loads((out / 'report.json').read_text())['passed']:
                sys.exit('Failed brush properties checks')
        elif not (out / (phase + '.ok')).exists():
            sys.exit('Missing completion marker')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--modules', type=Path, default=tools / 'local')
    parser.add_argument('--cases', nargs='+', choices=cases, default=cases)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(mode=0o700)
    files = {args.modules.resolve() / name: lib + '/kritaplugins/' + name
             for name in ('kritaskrita.so', 'kritatooltransform.so')}
    files[tools / 'local/libkritaui.so.20.0.0'] = lib + '/libkritaui.so.20.0.0'
    files[extension / 'skrita.action'] = '/opt/skrita/share/krita/actions/skrita.action'
    def capture():
        sources = [p for root in (tools, extension, repo / 'devtools/skrita-tests', repo / 'devtools/skrita-brushes',
                                    repo / 'plugins/tools/tool_transform2')
                   for p in root.rglob('*') if p.is_file() and 'local' not in p.parts
                   and '__pycache__' not in p.parts]
        return {str(path): digest(path) for path in [*files, *sources, repo / 'krita/data/bundles/Krita_4_Default_Resources.bundle']}
    hashes = capture()
    identity = subprocess.check_output(['podman','image','inspect',image,'--format','{{.Id}}'], text=True).strip()
    report = dict(revision=subprocess.check_output(['git','-C',repo,'rev-parse','HEAD'], text=True).strip(),
                  hashes=hashes, image=identity, exits={})
    for case in args.cases:
        folder = output / case
        folder.mkdir()
        cmd = ['podman','run','--rm','--pull=never','--network=none','--security-opt=label=disable',
               '-v',str(repo)+':/src:ro','-v',str(folder)+':/out:rw','-e','SKRITA_PREFIX=/opt/skrita']
        for path, target in files.items():
            cmd.extend(['-v', f'{path}:{target}:ro'])
        with (folder / 'run.log').open('w') as log:
            code = subprocess.call([*cmd, identity, 'python3','/src/devtools/skrita/verify-sprint.py',
                                    '--inside', case], stdout=log, stderr=subprocess.STDOUT)
        report['exits'][case] = code
        print(case, code, flush=True)
        (output / 'manifest.json').write_text(json.dumps(report, indent=2))
    report['unchanged'] = capture() == hashes
    (output / 'manifest.json').write_text(json.dumps(report, indent=2))
    return int(not report['unchanged'] or any(report['exits'].values()))


if __name__ == '__main__':
    if sys.argv[1:2] == ['--inside']:
        inside(sys.argv[2])
    else:
        sys.exit(main())
