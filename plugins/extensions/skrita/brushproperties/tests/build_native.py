#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build and test only inside a fresh localhost/skrita-sprint1-ready container.

Requires the checkout mounted read-only at /src. This harness freezes plugin
sources, uses the image's real Qt5 SDK/compiler/linker arguments, and modifies
only disposable container files. The production source has no test actions.
"""
import concurrent.futures
import hashlib
import json
from pathlib import Path
import shlex
import shutil
import subprocess
import sys

ROOT = Path('/integration')
SNAPSHOT = ROOT / 'snapshot/skrita'
SOURCE = Path('/src/plugins/extensions/skrita')
TESTS = Path(__file__).resolve().parent
ROOT.mkdir(exist_ok=True)
shutil.copytree(SOURCE, SNAPSHOT, dirs_exist_ok=True)
commands = json.loads(Path('/build/compile_commands.json').read_text())
base = next(c for c in commands if c['file'].endswith('/SkritaWorkspace.cpp'))


def arguments(entry):
    return [a.replace('\\"', '"').replace(str(SOURCE), str(SNAPSHOT))
            for a in shlex.split(entry['command'])]


def compile_entry(entry):
    subprocess.run(arguments(entry), cwd='/build', check=True)


subprocess.run(['/usr/lib/qt5/bin/moc', str(SNAPSHOT / 'SkritaWorkspace.h'),
                '-o', '/build/plugins/extensions/skrita/kritaskrita_autogen/EWIEGA46WW/moc_SkritaWorkspace.cpp'], check=True)
entries = [c for c in commands if '/plugins/extensions/skrita/' in c['file']
           and Path(c['file']).exists() and not c['file'].endswith('/SkritaWorkspace.cpp')]
with concurrent.futures.ThreadPoolExecutor(max_workers=2) as executor:
    list(executor.map(compile_entry, entries))

panel_args = arguments(base)
panel_args[panel_args.index('-o') + 1] = str(ROOT / 'BrushProperties.o')
panel_args[panel_args.index('-c') + 1] = str(SNAPSHOT / 'brushproperties/BrushProperties.cpp')
subprocess.run(panel_args, cwd='/build', check=True)

workspace = (SNAPSHOT / 'SkritaWorkspace.cpp').read_text()
workspace = workspace.replace('#include "SkritaWorkspace.h"', '''#include "SkritaWorkspace.h"
#include "brushproperties/BrushProperties.h"
#include <brushengine/kis_locked_properties_server.h>
#include <brushengine/kis_paintop_preset.h>
#include <kis_canvas_resource_provider.h>
''')
if 'registerSkritaBrushProperties(this, viewManager());' not in workspace:
    workspace = workspace.replace('registerSkritaLagoon(this, viewManager(), hooks);',
                                  'registerSkritaLagoon(this, viewManager(), hooks);\nregisterSkritaBrushProperties(this, viewManager());')
# Test the exported lock APIs without exposing test hooks in the real product.
workspace = workspace.replace('registerSkritaLagoon(this, viewManager(), hooks);', '''registerSkritaLagoon(this, viewManager(), hooks);
    auto *lockProbe = new QAction(this);
    lockProbe->setObjectName(QStringLiteral("skrita_test_lock_size"));
    lockProbe->setCheckable(true);
    viewManager()->actionCollection()->addAction(lockProbe->objectName(), lockProbe);
    connect(lockProbe, &QAction::toggled, this, [this](bool locked) {
        KisPropertiesConfigurationSP config = new KisPropertiesConfiguration();
        config->setProperty("PressureSize", true);
        if (locked) KisLockedPropertiesServer::instance()->addToLockedProperties(config);
        else KisLockedPropertiesServer::instance()->removeFromLockedProperties(config);
        viewManager()->canvasResourceProvider()->currentPreset()->updateProxy()->notifySettingsChanged();
    });
    auto *queryProbe = new QAction(this);
    queryProbe->setObjectName(QStringLiteral("skrita_test_query_lock"));
    queryProbe->setCheckable(true);
    viewManager()->actionCollection()->addAction(queryProbe->objectName(), queryProbe);
    connect(queryProbe, &QAction::triggered, this, [queryProbe] {
        queryProbe->setChecked(KisLockedPropertiesServer::instance()->hasProperty(QStringLiteral("PressureSize")));
    });
''')
(ROOT / 'SkritaWorkspace.cpp').write_text(workspace)
workspace_args = arguments(base)
workspace_args[workspace_args.index('-o') + 1] = str(ROOT / 'SkritaWorkspace.o')
workspace_args[workspace_args.index('-c') + 1] = str(ROOT / 'SkritaWorkspace.cpp')
subprocess.run(workspace_args, cwd='/build', check=True)
link = subprocess.check_output(['ninja', '-C', '/build', '-t', 'commands', 'kritaskrita'], text=True).splitlines()[-1]
link_args = shlex.split(link.split(' && ')[1])
link_args[link_args.index('-o') + 1] = str(ROOT / 'kritaskrita.so')
link_args = [str(ROOT / 'SkritaWorkspace.o') if a.endswith('/SkritaWorkspace.cpp.o') else a for a in link_args]
link_args.insert(link_args.index('-o'), str(ROOT / 'BrushProperties.o'))
subprocess.run(link_args, cwd='/build', check=True)
shutil.copy2(ROOT / 'kritaskrita.so', '/opt/skrita/lib/x86_64-linux-gnu/kritaplugins/kritaskrita.so')
manifest = {str(p.relative_to(SNAPSHOT)): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in sorted(SNAPSHOT.rglob('*')) if p.is_file()}
manifest['binary'] = hashlib.sha256((ROOT / 'kritaskrita.so').read_bytes()).hexdigest()
(ROOT / 'source-hashes.json').write_text(json.dumps(manifest, indent=2))
shutil.copy2(TESTS / 'native_probe.py', '/tmp/brush_properties_probe.py')
subprocess.run([sys.executable, str(TESTS / 'run_native.py')], check=True)
