#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run only in the disposable matching image, /src:ro, /out:rw, cwd=/build."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess

out = Path('/out')
source = Path('/src/libs/ui/KisDocument.cpp')
entry, = [e for e in json.loads(Path('/build/compile_commands.json').read_text())
          if e['file'] == str(source)]
assert entry['directory'] == '/build'
commands = subprocess.check_output(['ninja', '-t', 'commands', 'kritaui'], text=True).splitlines()
links = [line for line in commands if ' -o bin/libkritaui.so.20.0.0 ' in line]
assert len(links) == 1, 'Unexpected kritaui link graph'
steps = [entry['command'], links[0]]
(out / 'native-commands.json').write_text(json.dumps(steps, indent=2) + '\n')
for step in steps:
    subprocess.run(['/bin/sh', '-ec', step], check=True)
library = Path('/build/bin/libkritaui.so.20.0.0')
shutil.copy2(library, out / library.name)
# Installation exists only in this throwaway container, never on the host.
shutil.copy2(library, '/opt/skrita/lib/x86_64-linux-gnu/' + library.name)
sha = lambda p: hashlib.sha256(Path(p).read_bytes()).hexdigest()
metadata = {'source_sha256': sha(source), 'library_sha256': sha(library),
            'compile_commands_sha256': sha('/build/compile_commands.json'),
            'commands_sha256': sha(out / 'native-commands.json')}
(out / 'native-build.json').write_text(json.dumps(metadata, indent=2) + '\n')
print(json.dumps(metadata, indent=2), flush=True)
