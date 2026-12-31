# SPDX-License-Identifier: GPL-2.0-or-later
"""Launch a disposable Xvfb/profile and require a passing interaction report."""
import os,pathlib,subprocess,time
if not pathlib.Path('/run/.containerenv').exists():
 raise SystemExit('Run only inside the isolated layer test container.')
test_dir=pathlib.Path(__file__).resolve().parent
root=pathlib.Path('/layers-test-profile')
pathlib.Path('/layers-result/result.json').unlink(missing_ok=True)
for part in ('home','config','data','cache','state','runtime','tmp'):(root/part).mkdir(parents=True,exist_ok=True)
(root/'runtime').chmod(0o700)
plugins=root/'data/krita/pykrita';plugins.mkdir(parents=True,exist_ok=True)
(plugins/'layersprobe').mkdir(exist_ok=True)
(plugins/'layersprobe/__init__.py').write_text(f'''from krita import Krita,Extension
from PyQt5.QtCore import QTimer
import sys
sys.path.insert(0,{str(test_dir)!r})
class Probe(Extension):
 def setup(self):self.started=False
 def createActions(self,window):
  if self.started:return
  self.started=True
  QTimer.singleShot(1800,self.run)
 def run(self):
  import importlib
  run=importlib.import_module("interaction").run
  run([])
  # Return from the interaction callback before native synchronized events
  # finish. Only then clear test-document dirty state and close native views.
  # Clearing it inside run() can precede deferred native dirty notifications.
  QTimer.singleShot(100,self.finish)
 def finish(self):
  app=Krita.instance()
  for doc in app.documents():
   doc.setModified(False)
   doc.close()
  for window in app.windows():window.qwindow().close()
Krita.instance().addExtension(Probe(Krita.instance()))
''')
(plugins/'kritapykrita_layersprobe.desktop').write_text('''[Desktop Entry]
Type=Service
ServiceTypes=Krita/PythonPlugin
X-KDE-Library=layersprobe
X-Python-2-Compatible=false
Name=Disposable visual probe
Comment=Local Xvfb validation
''')
(root/'config/kritarc').write_text('[python]\nenable_layersprobe=true\n')
(root/'config/pykritarc').write_text('[python]\nenable_layersprobe=true\n')
env=dict(os.environ,HOME=str(root/'home'),XDG_CONFIG_HOME=str(root/'config'),XDG_DATA_HOME=str(root/'data'),XDG_CACHE_HOME=str(root/'cache'),XDG_STATE_HOME=str(root/'state'),XDG_RUNTIME_DIR=str(root/'runtime'),TMPDIR=str(root/'tmp'),XDG_CONFIG_DIRS=str(root/'config'),XDG_DATA_DIRS='/opt/skrita/share:/usr/local/share:/usr/share',QT_PLUGIN_PATH='/opt/skrita/lib/x86_64-linux-gnu/plugins',QML2_IMPORT_PATH='/opt/skrita/lib/x86_64-linux-gnu/qml',LD_LIBRARY_PATH='/opt/skrita/lib/x86_64-linux-gnu',QT_QPA_PLATFORM='xcb',KRITA_QPA_PLATFORM_OVERRIDE='xcb',QT_STYLE_OVERRIDE='Fusion',QT_QUICK_BACKEND='software',QT_QPA_PLATFORMTHEME='generic',SKRITA_WORKSPACE='1',PYTHONPATH='/tmp',DISPLAY=':97')
for name in ('WAYLAND_DISPLAY','DBUS_SESSION_BUS_ADDRESS','DBUS_SYSTEM_BUS_ADDRESS'):env.pop(name,None)
x=subprocess.Popen(['Xvfb',':97','-screen','0','1440x1000x24','-nolisten','tcp'],stdout=open('/layers-native-xvfb.log','w'),stderr=subprocess.STDOUT)
try:
 for _ in range(50):
  if pathlib.Path('/tmp/.X11-unix/X97').exists():break
  time.sleep(.1)
 with open('/layers-native.log','w') as log:
  r=subprocess.run(['timeout','-k','3','180','/opt/skrita/bin/krita','--nosplash'],env=env,stdout=log,stderr=subprocess.STDOUT)
 print('app exit',r.returncode)
 report=pathlib.Path('/layers-result/result.json')
 print(report.read_text() if report.exists() else pathlib.Path('/layers-native.log').read_text()[-8000:])
 import json
 if r.returncode != 0 or not report.exists() or json.loads(report.read_text()).get('status') != 'passed':raise SystemExit(1)
finally:x.terminate();x.wait()
