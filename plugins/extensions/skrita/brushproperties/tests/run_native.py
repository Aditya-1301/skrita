import os,pathlib,subprocess,json
root=pathlib.Path('/brush-properties-profile')
pathlib.Path('/brush-properties-result/report.json').unlink(missing_ok=True)
for part in ('home','config','data','cache','state','runtime','tmp'):(root/part).mkdir(parents=True,exist_ok=True)
(root/'runtime').chmod(0o700)
plugins=root/'data/krita/pykrita';plugins.mkdir(parents=True,exist_ok=True)
(plugins/'brushpropertiesprobe').mkdir(exist_ok=True)
(plugins/'brushpropertiesprobe/__init__.py').write_text('''from krita import Krita,Extension
from PyQt5.QtCore import QTimer
import sys
sys.path.insert(0,'/tmp')
class Probe(Extension):
 def setup(self):self.started=False
 def createActions(self,window):
  if self.started:return
  self.started=True
  QTimer.singleShot(1800,self.run)
 def run(self):
  from brush_properties_probe import run
  run()
Krita.instance().addExtension(Probe(Krita.instance()))
''')
(plugins/'kritapykrita_brushpropertiesprobe.desktop').write_text('''[Desktop Entry]
Type=Service
ServiceTypes=Krita/PythonPlugin
X-KDE-Library=brushpropertiesprobe
X-Python-2-Compatible=false
Name=Disposable Brush Properties probe
Comment=Isolated native Xvfb tests
''')
(root/'config/kritarc').write_text('[python]\nenable_brushpropertiesprobe=true\n')
(root/'config/pykritarc').write_text('[python]\nenable_brushpropertiesprobe=true\n')
env=dict(os.environ,HOME=str(root/'home'),XDG_CONFIG_HOME=str(root/'config'),XDG_DATA_HOME=str(root/'data'),XDG_CACHE_HOME=str(root/'cache'),XDG_STATE_HOME=str(root/'state'),XDG_RUNTIME_DIR=str(root/'runtime'),TMPDIR=str(root/'tmp'),XDG_CONFIG_DIRS=str(root/'config'),XDG_DATA_DIRS='/opt/skrita/share:/usr/local/share:/usr/share',QT_PLUGIN_PATH='/opt/skrita/lib/x86_64-linux-gnu/plugins',QML2_IMPORT_PATH='/opt/skrita/lib/x86_64-linux-gnu/qml',LD_LIBRARY_PATH='/opt/skrita/lib/x86_64-linux-gnu',QT_QPA_PLATFORM='xcb',KRITA_QPA_PLATFORM_OVERRIDE='xcb',QT_STYLE_OVERRIDE='Fusion',QT_QUICK_BACKEND='software',QT_QPA_PLATFORMTHEME='generic',SKRITA_WORKSPACE='1',PYTHONPATH='/tmp')
for name in ('DISPLAY','WAYLAND_DISPLAY','DBUS_SESSION_BUS_ADDRESS','DBUS_SYSTEM_BUS_ADDRESS'):env.pop(name,None)
with open('/brush-properties-native.log','w') as log:
 result=subprocess.run(['timeout','-k','3','100','xvfb-run','-a','-s','-screen 0 1440x1000x24 -nolisten tcp','/opt/skrita/bin/krita','--nosplash'],env=env,stdout=log,stderr=subprocess.STDOUT)
print('APP_EXIT',result.returncode)
report=pathlib.Path('/brush-properties-result/report.json')
print(report.read_text() if report.exists() else pathlib.Path('/brush-properties-native.log').read_text()[-12000:])
raise SystemExit(0 if result.returncode==0 and report.exists() and json.loads(report.read_text()).get('passed') else 1)
