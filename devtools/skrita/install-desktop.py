#!/usr/bin/env python3
"""Install the development desktop entry and icon for this checkout."""
import os
from pathlib import Path
import subprocess
import tempfile

tools = Path(__file__).resolve().parent
data = Path(os.environ.get('XDG_DATA_HOME') or Path.home() / '.local/share')
if not data.is_absolute():
    raise SystemExit('XDG_DATA_HOME must be absolute')
launcher = str(tools / 'run-container.sh')
if any(c in launcher for c in '\n\r'):
    raise SystemExit('Unsupported newline in checkout path')
# Quote Exec arguments before applying desktop-entry string escaping.
quoted = ''.join(('\\' if c in '\\"$`' else '') + c for c in launcher)
argument = '"' + quoted.replace('\\', '\\\\').replace('%', '%%') + '"'
entry = (tools / 'skrita.desktop.in').read_text().replace('@LAUNCHER@', argument)
icon = tools.parents[1] / 'plugins/extensions/skrita/skrita.svg'
with tempfile.TemporaryDirectory() as tmp:
    candidate = Path(tmp) / 'skrita.desktop'
    candidate.write_text(entry)
    subprocess.run(['desktop-file-validate', candidate], check=True)
    for source, target in [(icon, data / 'icons/hicolor/scalable/apps/skrita.svg'),
                           (candidate, data / 'applications/skrita.desktop')]:
        target.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as staged:
            staged.write(source.read_bytes())
        Path(staged.name).chmod(0o644)
        os.replace(staged.name, target)
        print(target)
