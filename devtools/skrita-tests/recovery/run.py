#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""ADI-30: real Skrita recovery in a fresh, network-disabled Xvfb container."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
import traceback
import zipfile


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def write(path, data):
    path = Path(path)
    temporary = path.with_name(path.name + '.tmp')
    temporary.write_text(json.dumps(data, indent=2) + '\n')
    temporary.replace(path)


def valid_kra(path):
    try:
        with zipfile.ZipFile(path) as archive:
            return 'maindoc.xml' in archive.namelist() and archive.testzip() is None
    except (OSError, zipfile.BadZipFile):
        return False


def host(args):
    repo = Path(__file__).resolve().parents[3]
    plugin = args.plugin.resolve(strict=True)
    action = repo / 'plugins/extensions/skrita/skrita.action'
    native = args.native_library.resolve(strict=True) if args.native_library else None
    if args.output:
        out = args.output.resolve()
        out.mkdir(mode=0o700, parents=True, exist_ok=False)
    else:
        out = Path(tempfile.mkdtemp(prefix='skrita-adi30-'))
    revision = subprocess.check_output(['git', '-C', str(repo), 'rev-parse', 'HEAD'], text=True).strip()
    image = subprocess.check_output(['podman', 'image', 'inspect', args.image, '--format', '{{.Id}}'], text=True).strip()
    metadata = {'revision': revision, 'image': args.image, 'image_id': image,
                'module_path': str(plugin), 'module_sha256': sha(plugin),
                'action_sha256': sha(action), 'autosave_interval_seconds': 2,
                'native_library_path': str(native) if native else None,
                'native_library_sha256': sha(native) if native else None,
                'native_source_sha256': sha(repo / 'libs/ui/KisDocument.cpp'),
                'source_manifest': {str(p.relative_to(repo)): sha(p) for p in
                    sorted((repo / 'plugins/extensions/skrita').rglob('*')) if p.is_file()
                    and '__pycache__' not in p.parts},
                'harness_manifest': {p.name: sha(p) for p in Path(__file__).parent.glob('*.py')}}
    name = 'skrita-adi30-' + out.name.replace('.', '-')
    cmd = ['podman', 'run', '--rm', '--name', name, '--network', 'none',
           '--read-only', '--cap-drop=all', '--security-opt', 'label=disable',
           '--userns=keep-id', '--pids-limit', '512', '--ipc=private',
           '--tmpfs', '/tmp:rw,nosuid,nodev,size=1g,mode=1777',
           '--tmpfs', '/run:rw,nosuid,nodev,size=64m,mode=755',
           '-v', str(repo) + ':/src:ro', '-v', str(out) + ':/out:rw',
           '-v', str(plugin) + ':/opt/skrita/lib/x86_64-linux-gnu/kritaplugins/kritaskrita.so:ro',
           '-v', str(action) + ':/opt/skrita/share/krita/actions/skrita.action:ro',
           '--workdir', '/out', '--entrypoint', '/usr/bin/python3', image,
           '/src/devtools/skrita-tests/recovery/run.py', '--inside']
    transform = plugin.with_name('kritatooltransform.so')
    if transform.exists():
        metadata['transform_sha256'] = sha(transform)
        cmd[cmd.index('--workdir'):cmd.index('--workdir')] = [
            '-v', str(transform) + ':/opt/skrita/lib/x86_64-linux-gnu/kritaplugins/kritatooltransform.so:ro']
    if native:
        cmd[cmd.index('--workdir'):cmd.index('--workdir')] = [
            '-v', str(native) + ':/opt/skrita/lib/x86_64-linux-gnu/libkritaui.so.20.0.0:ro']
    write(out / 'build.json', metadata)
    commands = [cmd]
    if args.pid_reuse:
        commands = [cmd + ['--collision-mode', mode] for mode in ('seed', 'recover')]
    write(out / 'command.json', commands if args.pid_reuse else cmd)
    print('Artifacts: ' + str(out), flush=True)
    try:
        with (out / 'container.log').open('w') as log:
            for index, command in enumerate(commands):
                result = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, timeout=960)
                if result.returncode != 0:
                    break
                if args.pid_reuse and index == 0:
                    shutil.copyfile(out / 'result.json', out / 'collision-seed-result.json')
        code = result.returncode
    except (subprocess.TimeoutExpired, KeyboardInterrupt):
        # Container identity is unique to this run; never inspect/kill host Krita.
        subprocess.run(['podman', 'stop', '--time', '2', name], check=False)
        code = 1
    metadata['transform_unchanged_during_run'] = (
        'transform_sha256' not in metadata or sha(transform) == metadata['transform_sha256'])
    metadata['module_unchanged_during_run'] = sha(plugin) == metadata['module_sha256']
    metadata['action_unchanged_during_run'] = sha(action) == metadata['action_sha256']
    metadata['native_library_unchanged_during_run'] = not native or sha(native) == metadata['native_library_sha256']
    write(out / 'build.json', metadata)
    try:
        report = json.loads((out / 'result.json').read_text())
    except (OSError, ValueError):
        report = {'status': 'failed', 'error': 'Container did not produce result.json'}
    if not all(metadata[k] for k in ('module_unchanged_during_run', 'action_unchanged_during_run',
                                     'transform_unchanged_during_run', 'native_library_unchanged_during_run')):
        report.update(status='failed', error='Build inputs changed during execution; rerun with stable build')
    if args.pid_reuse and (out / 'collision-seed-result.json').exists():
        seed_report = json.loads((out / 'collision-seed-result.json').read_text())
        report['phases'] = seed_report['phases'] + report.get('phases', [])
        report['pid_reuse_containers'] = 2
    write(out / 'result.json', report)
    print(json.dumps(report, indent=2))
    print('Module SHA-256: ' + metadata['module_sha256'])
    return 0 if code == 0 and report['status'] == 'passed' else 1


def inside(collision_mode=None):
    out = Path('/out')
    profile = out / 'profile'
    plugin = profile / 'resources/pykrita/adi30recovery'
    plugin.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(Path(__file__).with_name('probe.py'), plugin / '__init__.py')
    (plugin.parent / 'kritapykrita_adi30recovery.desktop').write_text(
        '[Desktop Entry]\nType=Service\nServiceTypes=Krita/PythonPlugin\n'
        'X-KDE-Library=adi30recovery\nX-Python-2-Compatible=false\nName=Disposable ADI-30 recovery probe\n')
    (profile / 'config').mkdir(exist_ok=True)
    (profile / 'config/kritadisplayrc').write_text('[General]\nOpenGLRenderer=none\n')
    (profile / 'config/kritarc').write_text(
        'AutoSaveInterval=2\nautosavefileshidden=true\nCreateBackupFile=false\n'
        'ShowSessionManager=false\n'
        '[python]\nenable_adi30recovery=true\n')
    # No inherited host GUI, desktop bus, Python, or resource search environment.
    env = {'PATH': '/usr/bin:/bin', 'LANG': 'C.UTF-8', 'DISPLAY': ':99',
           'QT_QPA_PLATFORM': 'xcb', 'KRITA_QPA_PLATFORM_OVERRIDE': 'xcb',
           'QT_QPA_PLATFORMTHEME': 'generic', 'QT_STYLE_OVERRIDE': 'Fusion',
           'QT_QUICK_BACKEND': 'software', 'LIBGL_ALWAYS_SOFTWARE': '1',
           'PYTHONUNBUFFERED': '1', 'SKRITA_WORKSPACE': '1',
           'SKRITA_PREFIX': '/opt/skrita', 'SKRITA_PROFILE': str(profile),
           'SKRITA_RECOVERY_OUTPUT': str(out), 'PYTHONPATH': str(profile / 'resources/pykrita')}
    if collision_mode:
        env['SKRITA_RECOVERY_COLLISION'] = '1'
    build = json.loads((out / 'build.json').read_text())
    assert sha('/opt/skrita/lib/x86_64-linux-gnu/kritaplugins/kritaskrita.so') == build['module_sha256']
    assert sha('/opt/skrita/share/krita/actions/skrita.action') == build['action_sha256']
    if build.get('transform_sha256'):
        assert sha('/opt/skrita/lib/x86_64-linux-gnu/kritaplugins/kritatooltransform.so') == build['transform_sha256']
    if build.get('native_library_sha256'):
        assert sha('/opt/skrita/lib/x86_64-linux-gnu/libkritaui.so.20.0.0') == build['native_library_sha256']
    assert os.getuid() != 0, 'Save-failure permission test requires unprivileged keep-id user'
    xvfb_log = (out / 'xvfb.log').open('w')
    xvfb = subprocess.Popen(['Xvfb', ':99', '-screen', '0', '1440x1000x24', '-nolisten', 'tcp', '-ac'],
                            env=env, stdout=xvfb_log, stderr=subprocess.STDOUT)
    processes = []
    phases = []
    report = {'status': 'failed', 'phases': phases, 'isolation':
              {'network': 'none', 'display': 'container-only Xvfb :99', 'src': 'read-only',
               'uid': os.getuid(), 'profile': str(profile), 'mounted_module_sha256': build['module_sha256'],
               'mounted_native_library_sha256': build.get('native_library_sha256')}}
    try:
        deadline = time.monotonic() + 10
        while not Path('/tmp/.X11-unix/X99').exists():
            if xvfb.poll() is not None or time.monotonic() > deadline:
                raise RuntimeError('Private Xvfb failed to start')
            time.sleep(.05)

        if collision_mode:
            # Complete an X11 setup handshake before consuming namespace-local
            # helper PIDs. Xvfb's asynchronous keyboard startup can fork first.
            with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as client:
                client.settimeout(10)
                client.connect('/tmp/.X11-unix/X99')
                client.sendall(struct.pack('<BBHHHHH', ord('l'), 0, 11, 0, 0, 0, 0))
                assert client.recv(1) == b'\x01', 'Private X11 setup handshake failed'
            while True:
                helper = subprocess.Popen(['/bin/true'], env=env)
                assert helper.wait(timeout=5) == 0
                assert helper.pid <= 63, 'Namespace PID budget exceeded before Krita launch'
                if helper.pid == 63:
                    break
            report['isolation']['deterministic_krita_pid'] = 64

        def phase(mode, crash=False, filename=None, allow_failure=False):
            phase_env = dict(env, SKRITA_RECOVERY_PHASE=mode)
            log = (out / (mode + '.log')).open('w')
            argv = ['/src/devtools/skrita/launch.sh'] + ([str(filename)] if filename else [])
            child = subprocess.Popen(argv, env=phase_env, stdout=log, stderr=subprocess.STDOUT)
            processes.append(child)
            deadline = time.monotonic() + (300 if mode == 'recover' else 180)
            result = out / (mode + '.json')
            ready = out / (mode + '-ready.json')
            try:
                while child.poll() is None:
                    if crash and ready.exists():
                        marker = json.loads(ready.read_text())
                        assert marker['pid'] == child.pid, 'Crash marker is not from our own child'
                        autosaves = [Path(p) for p in marker['autosaves']]
                        assert autosaves and all(valid_kra(p) for p in autosaves), 'Incomplete native autosave'
                        archive = out / (mode + '-autosaves')
                        archive.mkdir()
                        for p in autosaves:
                            shutil.copyfile(p, archive / p.name)
                        # SIGKILL only this Popen child, after native autosave archive validation.
                        child.kill()
                        assert child.wait(timeout=5) == -signal.SIGKILL
                        item = {'phase': mode, 'status': 'passed', 'crashed_pid': child.pid,
                                'signal': 'SIGKILL', 'autosaves': marker['autosaves'],
                                'checks': marker['checks'], 'autosave_wait_seconds': marker['wait_seconds'],
                                'autosave_sha256': {p.name: sha(p) for p in autosaves}}
                        phases.append(item)
                        return item
                    if time.monotonic() > deadline:
                        child.send_signal(signal.SIGUSR1)
                        time.sleep(.2)
                        raise RuntimeError('Timeout in phase ' + mode)
                    time.sleep(.05)
                if child.returncode != 0 or not result.exists():
                    item = json.loads(result.read_text()) if result.exists() else {
                        'phase': mode, 'status': 'failed', 'error': 'Probe failed: ' + log.name}
                    item['exit_code'] = child.returncode
                    phases.append(item)
                    if allow_failure:
                        return item
                    raise RuntimeError('Probe failed in ' + mode + ': ' + log.name)
                item = json.loads(result.read_text())
                phases.append(item)
                assert item['status'] == 'passed', item
                return item
            finally:
                if child.poll() is None:
                    child.kill()
                    child.wait(timeout=5)
                log.close()

        if collision_mode == 'recover':
            phase('recover-collision-replaced')
            report.update(status='passed', collision_source_preserved=True)
            return 0
        seed = phase('seed', crash=True)
        if collision_mode == 'seed':
            report.update(status='passed', native_autosave_archive_crc_checked=True)
            return 0
        originals = {Path(p): sha(p) for p in seed['autosaves']}
        phase('cancel-recovery')
        assert all(p.exists() and sha(p) == digest for p, digest in originals.items())
        phase('recover')
        stale = list((profile / 'home').glob('*autosave.kra'))
        report['clean_save_removed_stale_recovery'] = not stale
        report['stale_autosaves_after_successful_save'] = {str(p): sha(p) for p in stale}
        # Check the real next startup without removing or hiding stale recovery.
        # Keep a failed prompt check in the report and finish independent tests.
        clean = phase('clean-restart', filename=out / 'saved/continued.kra', allow_failure=True)
        # Restore exact native autosave bytes from the owned crash, then test Discard All.
        archive = out / 'seed-autosaves'
        for p in archive.iterdir():
            shutil.copyfile(p, profile / 'home' / p.name)
        phase('discard-recovery')
        assert not list((profile / 'home').glob('*autosave.kra')), 'Discard All left recoverable files'
        phase('discard-clean-restart')
        # After Discard All removes the stale entry, independently check that
        # the successful retry Save actually persisted every continued edit.
        phase('saved-reopen', filename=out / 'saved/continued.kra')
        # Independent safety scenarios run only after the strict stale-startup check.
        # Restore only our archived crash entry for each fresh recovery instance.
        for scenario in ('recover-replaced', 'recover-inplace', 'recover-destination'):
            for p in archive.iterdir():
                shutil.copyfile(p, profile / 'home' / p.name)
            phase(scenario)
            for p in originals:
                assert p.exists(), scenario + ': owned source unexpectedly removed'
                p.unlink()  # only this explicitly restored test fixture, after assertions
        phase('ordinary-preservation', filename=out / 'saved/continued.kra')
        for p in originals:
            assert p.exists(), 'ordinary Save removed unrelated recovery source'
            p.unlink()
        target = out / 'saved/continued.kra'
        adjacent = target.with_name('.' + target.name + '-autosave.kra')
        shutil.copyfile(out / 'named-autosave-native.kra', adjacent)
        named_bytes = {p: sha(p) for p in (target, adjacent)}
        phase('cancel-named-recovery', filename=target)
        assert all(p.exists() and sha(p) == value for p, value in named_bytes.items()), 'Named recovery Cancel changed source files'
        adjacent.unlink()  # only the explicitly restored native test archive
        report['distinct_named_autosave_cancel_preserves_both_files'] = True
        report['native_identity_integration_scenarios'] = 'passed'
        report.update(status='passed'  if not stale and clean['status'] == 'passed' else 'failed',
                      native_autosave_archive_crc_checked=True, recovery_cancel_kept_exact_bytes=True)
        if report['status'] == 'failed':
            report['error'] = 'Successful save/clean exit left stale recovery; see clean-restart phase'
    except Exception:
        report['error'] = traceback.format_exc()
        print(report['error'], flush=True)
    finally:
        for child in processes:
            if child.poll() is None:
                child.kill()
                child.wait(timeout=5)
        xvfb.terminate()
        xvfb.wait(timeout=5)
        xvfb_log.close()
        write(out / 'result.json', report)
    return 0 if report['status'] == 'passed' else 1


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--plugin', type=Path, default=Path('/tmp/skrita-release-check/kritaskrita.so'))
    parser.add_argument('--native-library', type=Path, help='Private matching libkritaui.so.20.0.0 override')
    parser.add_argument('--image', default='localhost/skrita-sprint1-ready')
    parser.add_argument('--output', type=Path, help='New output directory; refuses existing directories')
    parser.add_argument('--pid-reuse', action='store_true', help='Fresh seed and recovery containers reusing PID and native document name')
    parser.add_argument('--collision-mode', choices=('seed', 'recover'), help=argparse.SUPPRESS)
    parser.add_argument('--inside', action='store_true', help=argparse.SUPPRESS)
    args = parser.parse_args()
    sys.exit(inside(args.collision_mode) if args.inside else host(args))
