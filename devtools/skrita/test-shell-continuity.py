#!/usr/bin/env python3
"""Real Krita/Qt shell integration test, using a disposable HOME and Xvfb.

Prepare a private profile (does not launch Krita):
  python3 devtools/skrita/test-shell-continuity.py --prepare /tmp/shell-runtime
Then start an isolated installed build with the exported environment printed by
that command. Keep an outer timeout: failures are written to checks.json and the
process exits with status 1. Never use an existing artwork/configuration profile.
Set SKRITA_TEST_CORRUPT=1 before --prepare to exercise corrupt saved state.
"""
import os
from pathlib import Path
import sys


def prepare(root):
    import json
    import shutil
    root = Path(root).resolve()
    profile = root / 'profile'
    if profile.exists():
        raise SystemExit('Refusing to overwrite an existing private test profile')
    plugin = profile / 'data/krita/pykrita/shellcontinuity'
    plugin.mkdir(parents=True)
    shutil.copyfile(__file__, plugin / '__init__.py')
    (plugin.parent / 'kritapykrita_shellcontinuity.desktop').write_text(
        '[Desktop Entry]\nType=Service\nServiceTypes=Krita/PythonPlugin\n'
        'X-KDE-Library=shellcontinuity\nX-Python-2-Compatible=false\n'
        'Name=Private shell continuity test\n')
    for name in ['home', 'config', 'cache', 'runtime']:
        (profile / name).mkdir(parents=True, exist_ok=True)
    (profile / 'runtime').chmod(0o700)
    (profile / 'config/kritarc').write_text(
        '[General]\nOpenGLRenderer=none\nUseOpenGL=false\nShowSessionManager=false\n'
        '[python]\nenable_shellcontinuity=true\n')
    if os.environ.get('SKRITA_TEST_CORRUPT') == '1':
        (profile / 'config/krita').mkdir(exist_ok=True)
        (profile / 'config/krita/skrita-workspace.ini').write_text(
            '[normal]\nwindow1\\active=true\nwindow1\\state=@ByteArray(corrupt)\n'
            '[overlays]\nlayers\\geometry=@Rect(99999 99999 -8 -8)\n')
    env = {f'XDG_{name}_HOME': str(profile / directory) for name, directory in
           [('CONFIG', 'config'), ('DATA', 'data'), ('CACHE', 'cache')]}
    env.update(HOME=str(profile / 'home'), XDG_RUNTIME_DIR=str(profile / 'runtime'),
               SKRITA_WORKSPACE='1', SKRITA_TEST_OUTPUT=str(root))
    (root / 'test-environment.json').write_text(json.dumps(env, indent=2))
    print(json.dumps(env, indent=2))


if __name__ == '__main__':
    if len(sys.argv) != 3 or sys.argv[1] != '--prepare':
        raise SystemExit(__doc__)
    prepare(sys.argv[2])
else:
    import base64
    import hashlib
    import json
    import traceback
    from krita import Krita, Extension
    from PyQt5.QtTest import QTest
    from PyQt5.QtCore import QObject, QEvent, QTimer, QCoreApplication, Qt, QSettings, QByteArray, QPoint, QElapsedTimer
    from PyQt5.QtWidgets import QApplication, QWidget, QAction, QTabBar, QToolBar, QDockWidget, QToolButton, QAbstractButton, QTreeView, QSpinBox, QMdiSubWindow, QMessageBox, QFileDialog

    checks = []
    output = Path(os.environ['SKRITA_TEST_OUTPUT'])

    def check(value, name):
        checks.append(dict(name=name, passed=bool(value)))
        print(('PASS ' if value else 'FAIL ') + name, flush=True)
        if not value:
            raise AssertionError(name)

    def pump():
        for _ in range(6):
            QApplication.processEvents()
            QCoreApplication.sendPostedEvents(None, QEvent.DeferredDelete)

    def settings():
        return QSettings(QSettings.IniFormat, QSettings.UserScope, 'krita', 'skrita-workspace')

    def action(window, name):
        result = next((a for a in (window.actions() + window.findChildren(QAction)) if a.objectName() == name), None)
        check(result is not None, 'native action exists: ' + name)
        return result

    def digest(doc):
        return hashlib.sha256(bytes(doc.pixelData(0, 0, doc.width(), doc.height()))).hexdigest()

    class Probe(Extension):
        def __init__(self, parent):
            super().__init__(parent)
            self.started = False
            self.modal = None

        def setup(self):
            pass

        def createActions(self, window):
            if not self.started:
                self.started = True
                # Event ordering only. Readiness is the first shell paint, not
                # a guessed startup duration or the document-only signal.
                self.watch = FirstPaint(self, window.qwindow())
                QApplication.instance().installEventFilter(self.watch)

        def shell(self, w, label, empty=False):
            check(w.menuBar().isHidden() and w.statusBar().isHidden(), label + ': native menu/status hidden')
            check(sorted(b.objectName() for b in w.findChildren(QToolBar) if not b.isHidden()) == ['skrita_compact_toolbar', 'skrita_menu_bar'], label + ': only Skrita menu and toolbar')
            check(all(d.isHidden() for d in w.findChildren(QDockWidget)), label + ': all native dockers hidden')
            check(not any(a.objectName() in ('skrita_toggle_workspace', 'skrita_restore_normal_workspace') for a in (w.actions() + w.findChildren(QAction))), label + ': no stock workspace actions')
            surface = w.findChild(QWidget, 'skrita_empty_shell')
            check(surface is not None and surface.isVisible() == empty, label + ': empty surface visibility')
            if empty:
                check(surface.geometry() == w.centralWidget().rect(), label + ': empty surface covers native welcome')
                for name in ('file_new', 'file_open'):
                    b = surface.findChild(QAbstractButton, 'skrita_empty_' + name)
                    check(b is not None and b.isVisible() and b.isEnabled(), label + ': enabled ' + name)
                    check(bool(b.text()) and b.palette().buttonText().color().lightness() < 150, label + ': readable dark label ' + name)
                    hit = w.centralWidget().childAt(b.mapTo(w.centralWidget(), b.rect().center()))
                    check(hit == b or b.isAncestorOf(hit), label + ': pointer reaches ' + name)
            else:
                for o in w.centralWidget().findChildren(QWidget, options=Qt.FindDirectChildrenOnly):
                    if o.objectName().startswith('skrita_overlay_') and o.isVisible():
                        check(w.centralWidget().rect().contains(o.geometry()), label + ': bounded ' + o.objectName())
                        p = QPoint(36, o.height()-36) if o.objectName() == 'skrita_overlay_lagoon' and not o.mask().isEmpty() else o.rect().center()
                        hit = w.centralWidget().childAt(o.mapToParent(p))
                        if hit != o and not o.isAncestorOf(hit):
                            print('POINTER_FAILURE', label, [(c.objectName(), c.geometry().getRect(), c.isVisible()) for c in w.centralWidget().findChildren(QWidget, options=Qt.FindDirectChildrenOnly)], 'HIT', hit.objectName() if hit else None, flush=True)
                            w.grab().save(str(output / 'pointer-failure.png'))
                        check(hit == o or o.isAncestorOf(hit), label + ': pointer reaches ' + o.objectName())

        def layers_ready(self, w, label):
            panel = w.findChild(QWidget, 'skrita_overlay_layers')
            tree = panel.findChild(QTreeView) if panel else None
            elapsed = QElapsedTimer()
            elapsed.start()
            while elapsed.elapsed() < 1500 and (tree is None or tree.model() is None or tree.model().rowCount() == 0):
                yield
            count = tree.model().rowCount() if tree and tree.model() else 0
            opacity = panel.findChild(QSpinBox, 'skrita_layer_opacity_percent') if panel else None
            print('LAYERS_CONTEXT', label, 'rows', count, 'opacity', opacity.value() if opacity else None, 'enabled', opacity.isEnabled() if opacity else None, flush=True)
            check(count > 0, label + ': real layer model populated')
            check(opacity is not None and opacity.isEnabled() and opacity.value() > 0, label + ': active layer opacity available')

        def reject_next_modal(self, w, save_first=False):
            result = []
            def handle():
                try:
                    modal = QApplication.activeModalWidget()
                    if modal is None or not modal.isVisible():
                        QTimer.singleShot(0, handle)
                        return
                    self.shell(w, 'inside modal', empty=w.findChild(QWidget, 'skrita_empty_shell').isVisible())
                    result.append(modal.metaObject().className())
                    if save_first and isinstance(modal, QMessageBox) and len(result) == 1:
                        # KisView::queryClose uses Yes/No/Cancel; other native
                        # save prompts use Save/Discard or role-based buttons.
                        button = modal.button(QMessageBox.Save) or modal.button(QMessageBox.Yes)
                        if button is None:
                            button = next((b for b in modal.buttons() if modal.buttonRole(b) in (QMessageBox.AcceptRole, QMessageBox.YesRole)), None)
                        check(button is not None, 'save prompt offers affirmative save button')
                        QTimer.singleShot(0, handle)
                        button.click()
                    else:
                        if save_first:
                            check(isinstance(modal, QFileDialog), 'Save enters native file dialog')
                        modal.reject()
                except Exception:
                    traceback.print_exc()
                    (output / 'checks.json').write_text(json.dumps(checks, indent=2))
                    if QApplication.activeModalWidget(): QApplication.activeModalWidget().reject()
                    os._exit(1)
            QTimer.singleShot(0, handle)
            return result

        def run(self):
            self.sequence = self.steps()
            self.advance()

        def advance(self):
            try:
                next(self.sequence)
            except StopIteration:
                return
            # Each generator suspension really leaves the outer Qt callback;
            # processEvents alone cannot release synchronized native signals.
            QTimer.singleShot(0, self.advance)

        def steps(self):
            try:
                app = Krita.instance()
                win = app.activeWindow()
                w = win.qwindow()
                w.resize(1440, 900)
                yield
                pump()
                if os.environ.get('QT_SCALE_FACTOR'):
                    scale = float(os.environ['QT_SCALE_FACTOR'])
                    check(w.devicePixelRatioF() == scale, f'actual Qt scale {scale}')
                if os.environ.get('SKRITA_TEST_DOCUMENT_START'):
                    opening = QElapsedTimer()
                    opening.start()
                    while not app.documents() and opening.elapsed() < 15000:
                        yield
                    check(len(app.documents()) == 1, 'CLI document startup opens real file')
                    self.shell(w, 'CLI document startup')
                    initial = app.documents()[0]
                    initial.setModified(False)
                    initial.close()
                    yield
                    pump()
                check(not app.documents(), 'zero-document startup has no synthetic document')
                self.shell(w, 'startup', True)
                w.grab().save(str(output / 'empty.png'))
                for name in ('file_new', 'file_open'):
                    result = self.reject_next_modal(w)
                    w.findChild(QAbstractButton, 'skrita_empty_' + name).click()
                    yield
                    pump()
                    check(bool(result), name + ' opens real native dialog')
                    self.shell(w, name + ' cancel', True)
                doc = app.createDocument(64, 48, 'Private shell continuity drawing', 'RGBA', 'U8', 'sRGB-elle-V2-srgbtrc.icc', 72)
                win.addView(doc)
                yield
                pump()
                # Make actual nonuniform pixels, then deliberately retain dirty state.
                blank_pixels = digest(doc)
                node = doc.rootNode().childNodes()[0]
                node.setPixelData(QByteArray(bytes([0x17, 0x52, 0xD1, 0xFF]) * (16*12)), 3, 4, 16, 12)
                doc.refreshProjection()
                doc.waitForDone()
                doc.setModified(True)
                yield
                pump()
                pixels = digest(doc)
                check(pixels != blank_pixels, 'real pixel edit changed the native image projection')
                check(doc.modified(), 'real drawing is dirty')
                self.shell(w, 'first document')
                yield from self.layers_ready(w, 'first document')
                for name in ('favourites', 'layers'):
                    if not settings().contains('overlays/' + name + '/visible'):
                        check(w.findChild(QWidget, 'skrita_overlay_' + name).isVisible(), 'first large drawing shows default ' + name)
                # Use the same menu actions as the artist, including when the
                # toolbar, brush strip and both pucks have already been hidden.
                button = w.findChild(QToolButton, 'skrita_window_button')
                menu = button.menu()
                items = {a.objectName(): a for a in menu.actions() if a.isCheckable()}
                panels = {
                    'skrita_show_toolbar': 'skrita_overlay_toolbar',
                    'skrita_show_lagoon': 'skrita_overlay_lagoon',
                    'skrita_toggle_favourites': 'skrita_overlay_favourites',
                    'skrita_toggle_layers': 'skrita_overlay_layers',
                    'skrita_show_brush_puck': 'skrita_overlay_brush_puck',
                    'skrita_show_colour_puck': 'skrita_overlay_colour_puck',
                    'skrita_show_brush_library': 'skrita_overlay_brush_library',
                    'skrita_show_brush_properties': 'skrita_overlay_brush_properties',
                    'skrita_show_colour_editor': 'skrita_colour_selector',
                }
                check(items.keys() == panels.keys(), 'Window menu covers all workspace surfaces')
                widgets = {key: w.findChild(QWidget, name) for key, name in panels.items()}
                bar = widgets['skrita_show_toolbar']
                strip = w.findChild(QToolBar, 'skrita_menu_bar')
                check(bar.parentWidget() == w.centralWidget() and bar.mapToGlobal(QPoint()).y() >
                      strip.mapToGlobal(strip.rect().bottomLeft()).y(), 'toolbar floats below the fixed menu')
                for tabs in w.centralWidget().findChildren(QTabBar):
                    if tabs.isVisible() and tabs.parentWidget().inherits('QMdiArea'):
                        check(bar.mapToGlobal(QPoint()).y() > tabs.mapToGlobal(tabs.rect().bottomLeft()).y(),
                              'default toolbar clears document tabs')
                canvas_rect = w.centralWidget().geometry()
                grip = bar.findChild(QToolButton, 'skrita_move_toolbar')
                origin = bar.pos()
                QTest.mousePress(grip, Qt.LeftButton, pos=grip.rect().center())
                QTest.mouseRelease(grip, Qt.LeftButton, pos=grip.rect().center() + QPoint(0, 140))
                yield
                pump()
                check(bar.pos() == origin + QPoint(0, 140), 'toolbar can be moved over the canvas')
                QTest.mouseClick(bar.findChild(QToolButton, 'skrita_close_toolbar'), Qt.LeftButton)
                yield
                pump()
                check(not bar.isVisible() and not items['skrita_show_toolbar'].isChecked()
                      and button.isVisible() and canvas_rect == w.centralWidget().geometry(),
                      'corner close leaves menu and canvas unchanged')
                items['skrita_show_toolbar'].trigger()
                yield
                pump()
                check(bar.pos() == origin + QPoint(0, 140), 'reopened toolbar remembers position')
                action(w, 'skrita_reset_layout').trigger()
                yield
                pump()
                check(bar.pos() == origin, 'reset restores default toolbar position')
                menu.popup(button.mapToGlobal(button.rect().bottomLeft()))
                yield
                pump()
                check(menu.isVisible(), 'Window menu opens')
                w.grab().save(str(output / 'window-bar.png'))
                menu.grab().save(str(output / 'window-menu.png'))
                menu.hide()
                preset = win.activeView().currentBrushPreset().name()
                initial = {k for k, widget in widgets.items() if widget.isVisible()}
                toggle = action(w, 'skrita_toggle_ui')
                toggle.trigger()
                yield
                pump()
                check(button.isVisible() and not any(v.isVisible() for v in widgets.values()),
                      'Toggle UI leaves a reachable Window menu')
                toggle.trigger()
                yield
                pump()
                check(initial == {k for k, v in widgets.items() if v.isVisible()}, 'Toggle UI restores prior set')
                toggle.trigger()
                for key, item in items.items():
                    for show in (True, False):
                        corner = widgets[key].findChild(QToolButton, key.replace('skrita_show_', 'skrita_close_'))
                        if not show and key.startswith('skrita_show_') and corner:
                            QTest.mouseClick(corner, Qt.LeftButton)
                        else:
                            item.trigger()
                        yield
                        pump()
                        check(button.isVisible() and widgets[key].isVisible() == show and item.isChecked() == show,
                              key + ' independent visibility ' + str(show))
                        check(not any(v.isVisible() for k, v in widgets.items() if k != key),
                              key + ' leaves other panels hidden')
                check(win.activeView().currentBrushPreset().name() == preset and digest(doc) == pixels
                      and doc.modified(), 'visibility preserves preset, pixels and modified state')
                key = w.property('skrita_snapshot_key')
                normal = bytes(settings().value(key + '/state'))
                action(w, 'skrita_reset_layout').trigger()
                yield
                pump()
                check(action(w, 'skrita_reset_layout').shortcut().toString() == 'Ctrl+Shift+F12', 'CtrlShiftF12 resets Skrita')
                check(doc.modified() and digest(doc) == pixels, 'reset preserves actual pixels and dirty state')
                self.shell(w, 'reset')
                for b in w.findChildren(QToolBar):
                    if b.objectName() == 'mainToolBar': b.show()
                for d in w.findChildren(QDockWidget): d.show()
                w.menuBar().show()
                w.statusBar().show()
                w.centralWidget().currentWidget().raise_()
                yield
                pump()
                self.shell(w, 'native restore attempt')
                check(bytes(settings().value(key + '/state')) == normal, 'reconciliation preserves private native snapshot')
                # Closing the actual MDI subwindow exercises native queryClose,
                # including both direct Cancel and Save -> file chooser Cancel.
                for save_first in (False, True):
                    sub = next(s for s in w.findChildren(QMdiSubWindow) if s.isVisible())
                    result = self.reject_next_modal(w, save_first)
                    sub.close()
                    yield
                    pump()
                    check(bool(result), 'last-document close opens save confirmation')
                    check(doc in app.documents() and doc.modified() and digest(doc) == pixels, 'cancelled close preserves dirty drawing and pixels')
                    self.shell(w, 'save cancel' if save_first else 'last-document cancel')
                # Main-window close cancellation must likewise keep shell active.
                result = self.reject_next_modal(w)
                w.close()
                yield
                pump()
                check(bool(result) and w.isVisible() and doc in app.documents(), 'window-close Cancel keeps original window/document')
                self.shell(w, 'window close cancel')
                w2api = app.openWindow()
                w2 = w2api.qwindow()
                w2.show()
                w2.resize(800, 600)
                yield
                pump()
                self.shell(w2, 'second empty window', True)
                check(w2.property('skrita_snapshot_key') != key, 'independent native snapshot slots')
                w2api.addView(doc)
                yield
                pump()
                self.shell(w2, 'second window document')
                self.shell(w, 'first window remains Skrita')
                check(doc.modified() and digest(doc) == pixels, 'multiple windows preserve actual pixels/dirty state')
                next(s for s in w2.findChildren(QMdiSubWindow) if s.isVisible()).close()
                yield
                pump()
                self.shell(w2, 'second last-view close', True)
                self.shell(w, 'first window after other view close')
                w2.close()
                yield
                pump()
                check(doc.modified() and digest(doc) == pixels, 'other window closure preserves drawing')
                # Last-document successful close and reopen through native backend.
                saved = str(output / 'private-drawing.kra')
                doc.setBatchmode(True)
                check(doc.saveAs(saved), 'private drawing saved through native KRA backend')
                check(digest(doc) == pixels, 'native save preserves actual pixels')
                doc.setModified(False)
                doc.close()
                yield
                pump()
                check(not app.documents(), 'last document actually closed')
                self.shell(w, 'last document closed', True)
                native = QSettings(os.environ['XDG_CONFIG_HOME'] + '/kritarc', QSettings.IniFormat)
                native.sync()
                published = native.value('MainWindow/State', '')
                published = bytes(published) if isinstance(published, QByteArray) else str(published).encode()
                check(base64.b64decode(published) == normal, 'native welcome serialization retains private native snapshot')
                action(w, 'skrita_reset_layout').trigger()
                yield
                pump()
                self.shell(w, 'empty reset', True)
                newdoc = app.openDocument(saved)
                check(newdoc is not None, 'saved KRA reopens through native backend')
                win.addView(newdoc)
                yield
                pump()
                self.shell(w, 'reopened document')
                yield from self.layers_ready(w, 'reopened document')
                check(digest(newdoc) == pixels, 'reopened KRA contains identical actual pixels')
                w.grab().save(str(output / 'reopened.png'))
                w.resize(800, 600)
                action(w, 'skrita_reset_layout').trigger()
                yield
                pump()
                self.shell(w, 'small window')
                check(w.width() == 800 and w.height() == 600, 'shell fits 800x600')
                newdoc.setModified(False)
                newdoc.close()
                yield
                pump()
                self.shell(w, 'final empty shell', True)
                (output / 'checks.json').write_text(json.dumps(checks, indent=2))
                print('ALL CHECKS PASSED', len(checks), flush=True)
                w.close()
            except Exception:
                traceback.print_exc()
                (output / 'checks.json').write_text(json.dumps(checks, indent=2))
                # A failed modal test can strand nested dialogs. Hard failure
                # is intentional; normal success always closes native windows.
                os._exit(1)

    class FirstPaint(QObject):
        def __init__(self, probe, window):
            super().__init__(window)
            self.probe, self.window = probe, window
        def eventFilter(self, watched, event):
            if watched == self.window and event.type() == QEvent.Paint and self.window.findChild(QWidget, 'skrita_empty_shell'):
                QApplication.instance().removeEventFilter(self)
                QTimer.singleShot(0, self.probe.run)
            return False

    Krita.instance().addExtension(Probe(Krita.instance()))
