# SPDX-License-Identifier: GPL-2.0-or-later
"""Run inside the matching prebuilt Sprint 1 image only."""
import concurrent.futures
import os
from pathlib import Path
import shutil
import subprocess

# The image contains a prebuilt backend. A normal Ninja build would invalidate
# unrelated targets when a fresh source mount changes their timestamps.
subprocess.run(['cmake', '-S', '/src', '-B', '/build', '-DSKRITA_BUILD_WORKSPACE=ON'], check=True)
commands = subprocess.check_output(['ninja', '-t', 'commands', 'kritaskrita'], text=True)
steps = [line for line in commands.splitlines() if 'plugins/extensions/skrita/' in line]
if not (len(steps) > 3 and 'cmake_autogen' in steps[0] and 'rcc ' in steps[1]
        and all(' -c ' in line for line in steps[2:-1])
        and ' -o bin/kritaskrita.so ' in steps[-1]):
    raise SystemExit('Unexpected plugin build graph. Use a full native build.')


def run(line):
    subprocess.run(['/bin/sh', '-ec', line], check=True)


run(steps[0])
run(steps[1])
with concurrent.futures.ThreadPoolExecutor(int(os.environ['SKRITA_JOBS'])) as pool:
    list(pool.map(run, steps[2:-1]))
run(steps[-1])
shutil.copy2(Path('bin/kritaskrita.so'), '/out/kritaskrita.so')

# Build the matching transform module, including its static archive. Preserve
# Ninja's command order across code generation, compilation and link steps.
commands = subprocess.check_output(['ninja', '-t', 'commands', 'kritatooltransform'], text=True)
steps = [line for line in commands.splitlines() if 'plugins/tools/tool_transform2/' in line]
if not steps or ' -o bin/kritatooltransform.so ' not in steps[-1]:
    raise SystemExit('Unexpected transform build graph. Use a full native build.')
with concurrent.futures.ThreadPoolExecutor(int(os.environ['SKRITA_JOBS'])) as pool:
    pending = []
    for line in steps:
        if ' -c ' in line:
            pending.append(line)
        else:
            list(pool.map(run, pending))
            pending.clear()
            run(line)
shutil.copy2(Path('bin/kritatooltransform.so'), '/out/kritatooltransform.so')
