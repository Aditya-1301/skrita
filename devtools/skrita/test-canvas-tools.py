#!/usr/bin/env python3
"""Isolated real-Krita probe. Preparing a profile does not launch a GUI.

python3 devtools/skrita/test-canvas-tools.py --prepare /tmp/canvas-tools-probe
Launch the integrated build with the printed environment and an outer timeout.
Never install this test into an existing drawing profile. Results: checks.json.
"""
import json
import os
from pathlib import Path
import sys


def prepare(root):
    import shutil
    root = Path(root).resolve()
    if root.exists():
        raise SystemExit('Refusing to overwrite an existing test directory')
    plugin = root / 'data/krita/pykrita/skritacanvastest'
    plugin.mkdir(parents=True)
    shutil.copyfile(__file__, plugin / '__init__.py')
    (plugin.parent / 'kritapykrita_skritacanvastest.desktop').write_text(
        '[Desktop Entry]\nType=Service\nServiceTypes=Krita/PythonPlugin\n'
        'X-KDE-Library=skritacanvastest\nX-Python-2-Compatible=false\n'
        'Name=Private Skrita canvas tools test\n')
    for directory in ['home', 'config', 'cache', 'runtime']:
        (root / directory).mkdir()
    (root / 'runtime').chmod(0o700)
    (root / 'config/kritarc').write_text(
        '[General]\nOpenGLRenderer=none\nUseOpenGL=false\nShowSessionManager=false\n'
        '[python]\nenable_skritacanvastest=true\n')
    env = dict(HOME=str(root / 'home'), XDG_CONFIG_HOME=str(root / 'config'),
               XDG_DATA_HOME=str(root / 'data'), XDG_CACHE_HOME=str(root / 'cache'),
               XDG_RUNTIME_DIR=str(root / 'runtime'), SKRITA_WORKSPACE='1',
               SKRITA_CANVAS_TEST_OUTPUT=str(root))
    (root / 'environment.json').write_text(json.dumps(env, indent=2))
    print(json.dumps(env, indent=2))


if __name__ == '__main__':
    if len(sys.argv) != 3 or sys.argv[1] != '--prepare':
        raise SystemExit(__doc__)
    prepare(sys.argv[2])
elif os.environ.get('SKRITA_CANVAS_TEST_OUTPUT'):
    import hashlib
    import traceback
    from krita import Krita, Extension, Selection
    from PyQt5.QtCore import QCoreApplication, QEvent, QPointF, QTimer
    from PyQt5.QtWidgets import QAction, QApplication, QDialog, QToolButton, QWidget
    from PyQt5 import sip

    output = Path(os.environ['SKRITA_CANVAS_TEST_OUTPUT'])
    checks = []

    def check(value, name):
        checks.append(dict(name=name, passed=bool(value)))
        print(('PASS ' if value else 'FAIL ') + name, flush=True)
        if not value:
            raise AssertionError(name)

    def pump():
        for _ in range(6):
            QApplication.processEvents()
            QCoreApplication.sendPostedEvents(None, QEvent.DeferredDelete)

    def close_point(a, b):
        return abs(a.x() - b.x()) < 1.5 and abs(a.y() - b.y()) < 1.5

    class Probe(Extension):
        def setup(self):
            self.timer = None
            self.attempts = 0

        def createActions(self, window):
            if self.timer:
                return
            self.timer = QTimer(self)
            self.timer.timeout.connect(self.ready)
            self.timer.start(100)

        def ready(self):
            app = Krita.instance()
            window = app.activeWindow()
            group = window.qwindow().findChild(QWidget, 'skrita_canvas_tools') if window else None
            self.attempts += 1
            if group and group.isVisible():
                self.timer.stop()
                self.run(app, window, group)
            elif self.attempts >= 300:
                self.timer.stop()
                checks.append(dict(name='canvas controls became ready', passed=False))
                self.finish(1)

        def finish(self, code):
            (output / 'checks.json').write_text(json.dumps(checks, indent=2))
            os._exit(code)  # Only the disposable probe process, even on failure with an open document.

        def run(self, app, window, group):
            try:
                host = window.qwindow()

                def action(name):
                    result = host.findChild(QAction, name) or app.action(name)
                    check(result is not None, 'action exists: ' + name)
                    return result

                doc = app.createDocument(256, 192, 'Canvas tools probe', 'RGBA', 'U8', '', 120.0)
                # Exercise the transform on actual selected content.
                doc.rootNode().childNodes()[0].setPixelData(bytes([10, 20, 80, 255]) * 40 * 40, 20, 20, 40, 40)
                doc.refreshProjection()
                doc.waitForDone()
                window.addView(doc)
                # Finish deferred node activation before dispatching tool actions.
                check(doc.activeNode() is not None, "fixture paint layer activated")
                pump()
                check(group.width() <= 370 and group.height() == 44, 'toolbar size budget')
                check(group.isEnabled(), 'controls enabled with document')
                canvas = window.activeView().canvas()
                flip = action('skrita_flip_view')
                digest = hashlib.sha256(bytes(doc.pixelData(0, 0, 256, 192))).hexdigest()
                canvas.setRotation(0)
                canvas.setZoomLevel(2.0)
                canvas.setPreferredCenter(QPointF(83, 111))
                pump()
                def center_on_screen():
                    view = window.activeView()
                    image_to_flake, invertible = view.flakeToImageTransform().inverted()
                    assert invertible
                    return view.flakeToCanvasTransform().map(image_to_flake.map(QPointF(128, 96)))
                center = center_on_screen()
                before = canvas.preferredCenter()
                flipped = canvas.mirror()
                flip.trigger()
                pump()
                check(canvas.mirror() != flipped and flip.isChecked() == canvas.mirror(), 'flip and checked state')
                # preferredCenter is relative to the transformed bounding box.
                # Measure the image midpoint in actual canvas widget coordinates.
                check(close_point(center, center_on_screen()), 'panned image center remains fixed on screen')
                flip.trigger()
                pump()
                check(close_point(before, canvas.preferredCenter()), 'double flip restores pan')
                canvas.setRotation(27)
                pump()
                before = canvas.preferredCenter()
                zoom = canvas.zoomLevel()
                rotation = canvas.rotation()
                flip.trigger()
                flip.trigger()
                pump()
                check(close_point(before, canvas.preferredCenter()) and abs(canvas.zoomLevel() - zoom) < .001
                      and abs(canvas.rotation() - rotation) < .01, 'rotated double flip restores view')
                check(hashlib.sha256(bytes(doc.pixelData(0, 0, 256, 192))).hexdigest() == digest,
                      'view flipping preserves pixels')
                action('mirror_canvas').trigger()
                pump()
                check(flip.isChecked() == canvas.mirror(), 'native shortcut action synchronizes check')

                symmetry = group.findChild(QToolButton, 'skrita_drawing_symmetry_button')
                for name in ['hmirror_action', 'vmirror_action']:
                    proxy = action('skrita_canvas_' + name)
                    if not proxy.isChecked():
                        proxy.trigger()
                    pump()
                    check(action(name).isChecked() and symmetry.isChecked(), 'drawing axis and highlight: ' + name)
                for prefix in ['mirrorX', 'mirrorY']:
                    lock = action('skrita_canvas_' + prefix + '-lock')
                    lock.trigger()
                    check(lock.isChecked() == action(prefix + '-lock').isChecked(), 'native guide lock: ' + prefix)
                    show = action('skrita_canvas_' + prefix + '-hideDecorations')
                    show.trigger()
                    check(show.isChecked() != action(prefix + '-hideDecorations').isChecked(), 'show/hide inversion: ' + prefix)
                    action('skrita_canvas_' + prefix + '-moveToCenter').trigger()

                lasso = group.findChild(QToolButton, 'skrita_lasso_button')
                lasso.click()
                pump()
                panel = host.findChild(QDialog, 'skrita_canvas_tool_options')
                options = panel.findChild(QWidget, 'KisToolSelectOutlineoption widget')
                check(panel.isVisible() and lasso.isChecked() and options is not None,
                      'lasso opens actual native options')
                panel.close()
                pump()
                check(not sip.isdeleted(options) and not panel.isAncestorOf(options), 'closing restores live native options')
                lasso.click()
                pump()
                check(panel.isAncestorOf(options), 'reopening reuses same native option widget')
                selection = Selection()
                selection.select(20, 20, 40, 40, 255)
                doc.setSelection(selection)
                doc.waitForDone()
                pump()
                action('deselect').trigger()
                doc.waitForDone()
                check(doc.selection() is None, 'native deselect clears selection')
                action('reselect').trigger()
                doc.waitForDone()
                check(doc.selection() is not None, 'native reselect restores selection')
                transform = group.findChild(QToolButton, 'skrita_transform_button')
                transform.click()
                check(any(n.uniqueId() == doc.activeNode().uniqueId() for n in window.activeView().selectedNodes()),
                      "transform targets the active paint layer")
                pump()
                check(transform.isChecked() and not lasso.isChecked() and panel.isVisible(), 'transform tool and options')
                check(not sip.isdeleted(options) and not panel.isAncestorOf(options), 'tool switch restores lasso widget')
                native_transform = panel.findChild(QWidget, 'KisToolTransform option widget')
                check(native_transform is not None, 'native transform options are present')
                action('KritaShape/KisToolBrush').trigger()
                pump()
                check(not panel.isVisible() and not transform.isChecked(), 'native tool switch closes panel')
                group.hide()
                pump()
                check(not panel.isVisible(), 'workspace hide closes options')
                doc.setModified(False)
                doc.close()
                pump()
                self.finish(0)
            except Exception:
                (output / 'traceback.txt').write_text(traceback.format_exc())
                self.finish(1)

    Krita.instance().addExtension(Probe(Krita.instance()))
