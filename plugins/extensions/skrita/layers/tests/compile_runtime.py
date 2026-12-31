# SPDX-License-Identifier: GPL-2.0-or-later
"""Build current /src plugin, then add a staging-only workspace-state probe."""
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys

plugin = Path(__file__).resolve().parents[2]
if not Path('/run/.containerenv').exists() or not str(plugin).startswith('/tmp/'):
    raise SystemExit('Run only from a disposable /tmp plugin copy inside the isolated build container.')

if '--layers-only' not in sys.argv:
    # Regenerate the real plugin's CMake/autogen graph, including brushproperties
    # and future components. Hard-coded moc filenames and the image's old
    # compile_commands.json omit components added after that image was built.
    Path('/out').mkdir(exist_ok=True)
    subprocess.run([sys.executable, '/src/devtools/skrita/build-container-plugin.py'],
                   cwd='/build', env=dict(os.environ, SKRITA_JOBS=os.environ.get('SKRITA_JOBS', '2')), check=True)

# Only this source copy is instrumented. The export reads the real workspace
# state and neither changes native selection nor flushes synchronized events.
source = plugin / 'layers/SkritaLayers.cpp'
marker = '\n// SKRITA_LAYER_TEST_PROBE\n'
source.write_text(source.read_text().split(marker)[0] + marker + '''
#include <KisMainWindow.h>
extern "C" Q_DECL_EXPORT bool skritaLayersTestActive(QWidget *window) {
    auto *main = qobject_cast<KisMainWindow*>(window);
    auto *workspace = main ? main->viewManager()->findChild<SkritaWorkspace*>() : nullptr;
    return workspace && workspace->isActive();
}
''')

entries = json.loads(Path('/build/compile_commands.json').read_text())
entry = next(x for x in entries if x['file'].endswith('/skrita/layers/SkritaLayers.cpp'))
argv = [a.replace('/src/plugins/extensions/skrita', str(plugin)) for a in shlex.split(entry['command'])]
subprocess.run(argv, cwd='/build', check=True)
commands = subprocess.check_output(['ninja', '-t', 'commands', 'kritaskrita'], cwd='/build', text=True).splitlines()
link = next(c for c in reversed(commands) if ' -o bin/kritaskrita.so ' in c)
subprocess.run(link, shell=True, cwd='/build', check=True)
shutil.copy('/build/bin/kritaskrita.so', '/opt/skrita/lib/x86_64-linux-gnu/kritaplugins/kritaskrita.so')
shutil.copy('/src/plugins/extensions/skrita/skrita.action', '/opt/skrita/share/krita/actions/skrita.action')
print('BUILD PASSED', flush=True)
