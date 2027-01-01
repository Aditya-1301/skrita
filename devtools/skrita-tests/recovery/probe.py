# SPDX-License-Identifier: GPL-2.0-or-later
"""Private in-process Qt probe. Loaded only by run.py's disposable profile."""
import faulthandler
import signal
import hashlib
import json
import os
from pathlib import Path
import time
import traceback
import zipfile

from krita import InfoObject, Krita, Extension, ManagedColor
from PyQt5.QtCore import QObject, QEvent, QTimer, Qt, QPoint, QPointF
from PyQt5.QtGui import QColor, QMouseEvent
from PyQt5.QtTest import QTest
from PyQt5.QtWidgets import (QApplication, QWidget, QAction, QToolBar, QDockWidget,
                            QMdiSubWindow, QMessageBox, QFileDialog, QAbstractButton,
                            QListView, QRadioButton)

out = Path(os.environ['SKRITA_RECOVERY_OUTPUT'])
phase = os.environ['SKRITA_RECOVERY_PHASE']
checks = []
recover_phases = ('recover', 'recover-replaced', 'recover-inplace', 'recover-destination', 'recover-collision-replaced')
faulthandler.register(signal.SIGUSR1, all_threads=True)


def write(path, data):
    path = Path(path)
    temporary = path.with_name(path.name + '.tmp')
    temporary.write_text(json.dumps(data, indent=2) + '\n')
    temporary.replace(path)


def check(value, name):
    checks.append({'name': name, 'passed': bool(value)})
    print(('PASS ' if value else 'FAIL ') + name, flush=True)
    if not value:
        raise AssertionError(name)


def digest(data):
    return hashlib.sha256(bytes(data)).hexdigest()


def snapshot(doc):
    doc.waitForDone()
    w, h = doc.width(), doc.height()
    def node_state(node):
        return {'name': node.name(), 'type': node.type(), 'visible': node.visible(),
                'locked': node.locked(), 'opacity': node.opacity(), 'blend': node.blendingMode(),
                'pixels': digest(node.pixelData(0, 0, w, h)),
                'children': [node_state(n) for n in node.childNodes()]}
    return {'dimensions': [w, h], 'color_model': doc.colorModel(),
            'color_depth': doc.colorDepth(), 'color_profile': doc.colorProfile(),
            'projection': digest(doc.pixelData(0, 0, w, h)),
            'layers': [node_state(n) for n in doc.rootNode().childNodes()]}


def action(name):
    a = Krita.instance().action(name)
    check(a is not None and a.isEnabled(), 'enabled native action: ' + name)
    return a



def message_choice(modal, choices, label):
    button = next((modal.button(choice) for choice in choices if modal.button(choice) is not None), None)
    check(button is not None, label + ': native prompt button exists')
    print('MESSAGE BOX', modal.text(), [(b.text(), modal.standardButton(b)) for b in modal.buttons()], flush=True)
    QTest.mouseClick(button, Qt.LeftButton)


def wait_until(test, label, timeout=12):
    deadline = time.monotonic() + timeout
    while not test():
        if time.monotonic() > deadline:
            raise AssertionError('Timeout: ' + label)
        QTest.qWait(30)


def shell(w, label):
    check(w.menuBar().isHidden() and w.statusBar().isHidden(), label + ': native menu/status hidden')
    check(sorted(b.objectName() for b in w.findChildren(QToolBar) if not b.isHidden())
          == ['skrita_compact_toolbar', 'skrita_menu_bar'], label + ': only Skrita menu and toolbar')
    check(all(d.isHidden() for d in w.findChildren(QDockWidget)), label + ': native dockers hidden')
    check(w.findChild(QWidget, 'skrita_empty_shell') is not None, label + ': Skrita shell installed')


def stroke(doc, w, label, offset=0):
    app = Krita.instance()
    view = app.activeWindow().activeView()
    check(view is not None and view.document() == doc, label + ': active document owns canvas')
    node = next(n for n in doc.rootNode().childNodes() if n.name() == 'Ink')
    doc.setActiveNode(node)
    view.canvas().setZoomLevel(4.0)
    view.canvas().setPreferredCenter(QPointF(doc.width()/2, doc.height()/2))
    presets = app.resources('preset')
    selected = next((r for name, r in presets.items() if 'Basic-5' in name), None)
    if selected is None:
        selected = next((r for name, r in presets.items() if 'Basic' in name), None)
    check(selected is not None, label + ': deterministic native basic brush available')
    view.setCurrentBrushPreset(selected)
    view.setBrushSize(6)
    view.setPaintingOpacity(1)
    view.setPaintingFlow(1)
    view.setEraserMode(False)
    view.setForeGroundColor(ManagedColor.fromQColor(QColor(210, 25 + offset, 55), view.canvas()))
    action('KritaShape/KisToolBrush').trigger()
    QTest.qWait(250)
    canvases = [v for v in w.findChildren(QWidget)
                if 'Canvas' in v.metaObject().className() and v.isVisible()]
    candidates = [v for v in canvases if v.metaObject().className() == 'KisQPainterCanvas']
    print('CANVAS WIDGETS', [(v.metaObject().className(), v.objectName()) for v in canvases], flush=True)
    check(len(candidates) == 1, label + ': real software canvas widget found')
    canvas = candidates[0]
    canvas.setFocus(Qt.MouseFocusReason)
    start = canvas.rect().center() + QPoint(-110, -30 + offset)
    end = start + QPoint(150, 25)
    # Check the real widget hit: overlays must not intercept the test stroke.
    hit = w.childAt(canvas.mapTo(w, start))
    check(hit == canvas or canvas.isAncestorOf(hit), label + ': pointer reaches native canvas')
    before = snapshot(doc)
    QTest.mousePress(canvas, Qt.LeftButton, Qt.NoModifier, start)
    for i in range(1, 16):
        p = start + (end - start) * (i / 15)
        event = QMouseEvent(QEvent.MouseMove, QPointF(p), QPointF(canvas.mapToGlobal(p)),
                            Qt.NoButton, Qt.LeftButton, Qt.NoModifier)
        QApplication.sendEvent(canvas, event)
        QTest.qWait(12)
    QTest.mouseRelease(canvas, Qt.LeftButton, Qt.NoModifier, end)
    QTest.qWait(200)
    doc.waitForDone()
    after = snapshot(doc)
    check(after['projection'] != before['projection'], label + ': mouse stroke changes actual projection pixels')
    check(after['layers'] != before['layers'], label + ': mouse stroke changes actual layer pixels')
    check(doc.modified(), label + ': native stroke marks document dirty without setModified')
    # A native undo/redo round trip proves this was a real canvas command.
    action('edit_undo').trigger()
    QTest.qWait(100)
    check(snapshot(doc) == before, label + ': native undo restores exact layer/projection state')
    action('edit_redo').trigger()
    QTest.qWait(100)
    check(snapshot(doc) == after, label + ': native redo restores exact stroke')
    return after


class Probe(Extension):
    def __init__(self, parent):
        super().__init__(parent)
        self.busy = False
        self.painted = False
        self.recovery_seen = False
        self.recovery_rows = None
        self.named_recovery_seen = False
        self.finished = False
        self.started_at = time.monotonic()

    def setup(self):
        self.watch = PaintWatch(self)
        QApplication.instance().installEventFilter(self.watch)
        self.timer = QTimer()
        self.timer.timeout.connect(self.tick)
        self.timer.start(25)

    def createActions(self, window):
        pass

    def fail(self):
        error = traceback.format_exc()
        print(error, flush=True)
        write(out / (phase + '.json'), {'phase': phase, 'status': 'failed', 'checks': checks, 'error': error})
        os._exit(1)

    def startup_modal(self):
        modal = QApplication.activeModalWidget()
        if modal is None:
            return False
        if (phase == 'cancel-named-recovery' and
                modal.metaObject().className() == 'KisRecoverNamedAutosaveDialog'):
            check(not self.named_recovery_seen, 'distinct named autosave shows exactly one native prompt')
            self.named_recovery_seen = True
            radio = modal.findChild(QRadioButton, 'rbOpenAutosave')
            check(radio is not None and radio.isChecked(), 'distinct named prompt offers Open Autosave')
            button = modal.findChild(QAbstractButton, 'btCancel')
            check(button is not None, 'distinct named-autosave Cancel button exists')
            QTest.mouseClick(button, Qt.LeftButton)
            return True
        if (phase == 'recover-collision-replaced' and
                modal.metaObject().className() == 'KisRecoverNamedAutosaveDialog'):
            self.named_recovery_seen = True
            check(False, 'collision recovery must not offer the source as its own named autosave')
        if modal.metaObject().className() != 'KisAutoSaveRecoveryDialog':
            return True
        check(not self.recovery_seen, 'startup shows exactly one native recovery dialog')
        check(phase in ('cancel-recovery', 'discard-recovery') + recover_phases,
              'recovery dialog appears only when native autosave is expected')
        self.recovery_seen = True
        listing = modal.findChild(QListView)
        self.recovery_rows = listing.model().rowCount()
        check(self.recovery_rows == 1, 'native recovery offers exactly the crashed disposable sketch')
        modal.grab().save(str(out / (phase + '-dialog.png')))
        label = 'OK' if phase in recover_phases else {'cancel-recovery': 'Cancel', 'discard-recovery': 'Discard All'}[phase]
        button = next((b for b in modal.findChildren(QAbstractButton)
                       if b.text().replace('&', '').strip() == label), None)
        check(button is not None and button.isVisible(), 'native recovery button visible: ' + label)
        QTest.mouseClick(button, Qt.LeftButton)
        return True

    def tick(self):
        if self.busy or self.finished:
            return
        self.busy = True
        try:
            if time.monotonic() - self.started_at > 50:
                raise AssertionError('Startup readiness timeout')
            if self.startup_modal():
                return
            app = Krita.instance()
            win = app.activeWindow()
            if not self.painted or win is None:
                return
            if phase == 'cancel-named-recovery' and not self.named_recovery_seen:
                return
            expects_recovery = phase in ('cancel-recovery', 'discard-recovery') + recover_phases
            if expects_recovery and not self.recovery_seen:
                return
            if phase in recover_phases + ('clean-restart', 'saved-reopen', 'ordinary-preservation') and len(app.documents()) != 1:
                return
            self.finished = True
            self.timer.stop()
            self.run(win)
        except Exception:
            self.fail()
        finally:
            self.busy = False

    def modal_sequence(self, trigger, handlers, label):
        seen = []
        timer = QTimer()
        timer.setInterval(20)
        def handle():
            try:
                modal = QApplication.activeModalWidget()
                if modal is None:
                    return
                index = len(seen)
                check(index < len(handlers), label + ': no unexpected extra modal')
                kind, callback = handlers[index]
                check(isinstance(modal, kind), label + ': native ' + kind.__name__)
                seen.append(modal.metaObject().className())
                shell(Krita.instance().activeWindow().qwindow(), label + ' inside modal')
                if len(seen) == len(handlers):
                    timer.stop()
                callback(modal)
            except Exception:
                self.fail()
        timer.timeout.connect(handle)
        timer.start()
        try:
            trigger()
            wait_until(lambda: len(seen) == len(handlers), label + ' modal', timeout=8)
            QTest.qWait(150)
            check(QApplication.activeModalWidget() is None, label + ': modal dismissed')
        finally:
            timer.stop()
        return seen

    def preserved(self, doc, w, before, filename, label):
        check(doc in Krita.instance().documents() and doc.modified(), label + ': original document stays open/dirty')
        check(doc.fileName() == filename, label + ': document filename retained')
        check(snapshot(doc) == before, label + ': every layer and projection pixel retained')
        shell(w, label)

    def crash_sources(self):
        return {Path(os.environ['HOME']) / p.name: digest(p.read_bytes())
                for p in (out / 'seed-autosaves').iterdir()}

    def sources_preserved(self, sources, label):
        check(all(p.exists() and digest(p.read_bytes()) == value for p, value in sources.items()),
              label + ': original crash autosave remains byte-identical')

    def cancel_prompts(self, doc, w):
        before, filename = snapshot(doc), doc.fileName()
        sources = self.crash_sources()
        reject = lambda modal: QTest.keyClick(modal, Qt.Key_Escape)
        for save_first in (False, True):
            sub = next(s for s in w.findChildren(QMdiSubWindow) if s.isVisible())
            handlers = [(QMessageBox, lambda m: message_choice(m, (QMessageBox.Save, QMessageBox.Yes), 'close Save')),
                        (QFileDialog, reject)] if save_first else [(QMessageBox, lambda m: message_choice(m, (QMessageBox.Cancel,), 'close Cancel'))]
            label = 'close Save then chooser Cancel' if save_first else 'document close Cancel'
            self.modal_sequence(sub.close, handlers, label)
            self.preserved(doc, w, before, filename, label)
            self.sources_preserved(sources, label)
        self.modal_sequence(w.close, [(QMessageBox, lambda m: message_choice(m, (QMessageBox.Cancel,), 'close Cancel'))], 'window close Cancel')
        check(w.isVisible(), 'window close Cancel retains original window')
        self.preserved(doc, w, before, filename, 'window close Cancel')
        self.sources_preserved(sources, 'window close Cancel')
        self.modal_sequence(action('file_save').trigger, [(QFileDialog, reject)], 'direct Save chooser Cancel')
        self.preserved(doc, w, before, filename, 'direct Save chooser Cancel')
        self.sources_preserved(sources, 'direct Save chooser Cancel')

    def save_and_fail(self, doc, w):
        target = out / 'saved/continued.kra'
        target.parent.mkdir()
        expected = snapshot(doc)
        def choose(modal):
            modal.setDirectory(str(target.parent))
            modal.selectFile(str(target))
            save = next(b for b in modal.findChildren(QAbstractButton) if b.text().replace('&', '') == 'Save')
            QTest.mouseClick(save, Qt.LeftButton)
        # Exercise a genuine failed save while the recovered source is still tracked.
        sources = self.crash_sources()
        filename = doc.fileName()
        messages = []
        def dismiss(modal):
            messages.append(modal.text())
            check(modal.icon() in (QMessageBox.Critical, QMessageBox.Warning),
                  'failed recovered Save As presents native error')
            QTest.keyClick(modal, Qt.Key_Return)
        target.parent.chmod(0o500)
        try:
            self.modal_sequence(action('file_save_as').trigger,
                                [(QFileDialog, choose), (QMessageBox, dismiss)],
                                'unwritable recovered Save As')
            self.preserved(doc, w, expected, filename, 'failed recovered Save As')
            self.sources_preserved(sources, 'failed recovered Save As')
            check(bool(messages) and not target.exists(), 'failed recovered Save As creates no destination')
        finally:
            target.parent.chmod(0o700)
        # Exporting must never consume the recovery source.
        exported = out / 'recovery-export.kra'
        check(doc.exportImage(str(exported), InfoObject()), 'recovered document export succeeds')
        self.sources_preserved(sources, 'successful export')
        self.preserved(doc, w, expected, filename, 'successful export')
        # A second crash-like file is unrelated to this recovered document.
        unrelated = Path(os.environ['HOME']) / '.krita-999999-Unrelated-autosave.kra'
        unrelated.write_bytes(b'owned unrelated sentinel')
        self.modal_sequence(action('file_save_as').trigger, [(QFileDialog, choose)], 'successful native Save As')
        wait_until(lambda: target.exists() and not doc.modified(), 'native Save As completes')
        check(doc.fileName() == str(target), 'native Save As retains requested filename')
        check(snapshot(doc) == expected, 'native Save As preserves layered pixels')
        check(all(not p.exists() for p in sources), 'successful Save As removes exact original crash source')
        check(unrelated.read_bytes() == b'owned unrelated sentinel', 'successful Save As preserves unrelated crash-like file')
        unrelated.unlink()  # only this probe-created sentinel, after asserting preservation
        before_hash = digest(target.read_bytes())
        after = stroke(doc, w, 'after saved recovery', offset=50)
        adjacent = target.with_name('.' + target.name + '-autosave.kra')
        def complete_adjacent():
            try:
                with zipfile.ZipFile(adjacent) as archive:
                    return 'maindoc.xml' in archive.namelist() and archive.testzip() is None
            except (OSError, zipfile.BadZipFile):
                return False
        wait_until(complete_adjacent, 'native named-document timed autosave', timeout=18)
        check(doc.modified() and snapshot(doc) == after, 'native named autosave preserves dirty live pixels')
        (out / 'named-autosave-native.kra').write_bytes(adjacent.read_bytes())
        # Parent permissions, not a synthetic return value, make QSaveFile fail.
        # keep-id ensures this process is nonroot; directory is owned by this run.
        target.chmod(0o400)
        target.parent.chmod(0o500)
        messages = []
        def dismiss_error(modal):
            messages.append({'text': modal.text(), 'icon': modal.icon()})
            check(modal.icon() in (QMessageBox.Critical, QMessageBox.Warning), 'native save failure presents error or warning')
            modal.grab().save(str(out / 'save-failure.png'))
            QTest.keyClick(modal, Qt.Key_Return)
        try:
            self.modal_sequence(action('file_save').trigger, [(QMessageBox, dismiss_error)], 'unwritable directory Save')
            self.preserved(doc, w, after, str(target), 'failed Save')
            check(digest(target.read_bytes()) == before_hash, 'failed Save leaves last successful KRA byte-identical')
            check(bool(messages), 'real native save error observed')
        finally:
            target.parent.chmod(0o700)
            target.chmod(0o600)
        write(out / 'save-error.json', messages)
        action('file_save').trigger()
        wait_until(lambda: not doc.modified(), 'retry Save succeeds after directory restored')
        check(snapshot(doc) == after, 'retry Save preserves continued edits')
        write(out / 'saved-expected.json', after)
        w.grab().save(str(out / 'recovered-continued.png'))

    def identity_scenario(self, doc):
        doc.setAutosave(False)
        sources = self.crash_sources()
        check(len(sources) == 1, phase + ': one owned recovery source')
        source = next(iter(sources))
        if phase == 'ordinary-preservation':
            source.write_bytes(next((out / 'seed-autosaves').iterdir()).read_bytes())
        elif phase in ('recover-replaced', 'recover-collision-replaced'):
            replacement = out / 'identical-replacement.kra'
            replacement.write_bytes(source.read_bytes())
            replacement.replace(source)  # a new inode with exactly the same bytes
        elif phase == 'recover-inplace':
            with source.open('ab') as stream:
                stream.write(b'changed after recovery')
        if phase == 'recover-collision-replaced':
            check(not self.named_recovery_seen, 'collision recovery opens directly without redundant named-autosave prompt')
            seed = json.loads((out / 'seed-ready.json').read_text())
            suggested = Path(doc.fileName())
            generated = Path(os.environ['HOME']) / ('.krita-' + str(os.getpid()) + '-' + suggested.stem + '-autosave.kra')
            check(os.getpid() == seed['pid'], 'restarted container actually reuses crashed Krita PID')
            check(source == generated, 'legacy generated empty-path autosave equals captured crash path')
            write(out / 'collision-evidence.json', {'seed_pid': seed['pid'], 'recovery_pid': os.getpid(),
                  'source': str(source), 'generated_empty_path_autosave': str(generated)})
        before_hash = digest(source.read_bytes())
        expected = snapshot(doc)
        target = source if phase == 'recover-destination' else out / (phase + '.kra')
        doc.setModified(True)
        check(doc.saveAs(str(target)), phase + ': native API Save As succeeds')
        wait_until(lambda: not doc.modified(), phase + ': saved clean')
        check(source.exists(), phase + ': recovery pathname preserved')
        if phase != 'recover-destination':
            check(digest(source.read_bytes()) == before_hash, phase + ': source bytes preserved')
        else:
            with zipfile.ZipFile(source) as archive:
                check(archive.testzip() is None and 'maindoc.xml' in archive.namelist(),
                      'chosen recovery-path destination is a complete saved KRA')
        check(snapshot(doc) == expected, phase + ': live layered pixels preserved')
        # A second successful save must not later delete the rejected replacement.
        if phase in ('recover-replaced', 'recover-inplace', 'recover-collision-replaced'):
            doc.setModified(True)
            check(doc.saveAs(str(target)), phase + ': second save succeeds')
            check(source.exists() and digest(source.read_bytes()) == before_hash,
                  phase + ': second save still preserves source')
        doc.waitForDone()

    def run(self, win):
        app = Krita.instance()
        w = win.qwindow()
        check('/opt/skrita/lib/x86_64-linux-gnu/kritaplugins/kritaskrita.so' in Path('/proc/self/maps').read_text(),
              'production module is actually mapped in this UI child')
        check('/opt/skrita/lib/x86_64-linux-gnu/libkritaui.so.20.0.0' in Path('/proc/self/maps').read_text(),
              'matching native UI library is actually mapped in this UI child')
        w.resize(1440, 900)
        QTest.qWait(200)
        shell(w, phase)
        if phase == 'seed':
            check(not app.documents(), 'fresh profile has no existing artwork')
            check(app.readSetting('', 'AutoSaveInterval', '') == '2', 'effective native autosave interval is two seconds')
            doc = app.createDocument(128, 96, 'document_0' if os.environ.get('SKRITA_RECOVERY_COLLISION') else 'Disposable ADI-30 recovery sketch', 'RGBA', 'U8', 'sRGB-elle-V2-srgbtrc.icc', 72)
            doc.setAutosave(False)
            for node in doc.rootNode().childNodes():
                node.remove()
            for name, rgba, visible, opacity in (
                    ('Paper', (239, 237, 232, 255), True, 255),
                    ('Hidden guide', (32, 140, 210, 255), False, 91),
                    ('Ink', (0, 0, 0, 0), True, 255)):
                node = doc.createNode(name, 'paintlayer')
                check(doc.rootNode().addChildNode(node, None), 'create fixture layer: ' + name)
                check(node.setPixelData(bytes(rgba) * (128 * 96), 0, 0, 128, 96), 'set fixture layer pixels: ' + name)
                node.setVisible(visible)
                node.setOpacity(opacity)
            doc.refreshProjection()
            doc.waitForDone()
            win.addView(doc)
            app.setActiveDocument(doc)
            QTest.qWait(200)
            # Fixture setup is deliberately separated from the actual UI edit.
            doc.setModified(False)
            check(not doc.modified(), 'fixture is clean before real UI stroke')
            check(not list(Path(os.environ['HOME']).glob('*autosave.kra')), 'no fixture autosave predates UI edit')
            doc.setAutosave(True)
            check(doc.autosave(), 'native document autosave remains enabled in Skrita')
            expected = stroke(doc, w, 'before crash')
            write(out / 'crash-expected.json', expected)
            home = Path(os.environ['HOME'])
            start = time.monotonic()
            def complete():
                files = list(home.glob('*autosave.kra'))
                if len(files) != 1:
                    return False
                try:
                    with zipfile.ZipFile(files[0]) as archive:
                        return 'maindoc.xml' in archive.namelist() and archive.testzip() is None
                except (OSError, zipfile.BadZipFile):
                    return False
            wait_until(complete, 'native timed autosave', timeout=18)
            check(doc.modified(), 'timed autosave keeps unsaved UI edits dirty')
            check(snapshot(doc) == expected, 'timed autosave preserves live layers/pixels')
            w.grab().save(str(out / 'before-crash.png'))
            write(out / (phase + '-ready.json'), {'pid': os.getpid(), 'autosaves': [str(p) for p in home.glob('*autosave.kra')],
                                                'wait_seconds': time.monotonic() - start, 'checks': checks})
            # Parent process owns crash timing; leave the actual GUI event loop running.
            return
        elif phase in recover_phases:
            check(len(app.documents()) == 1, 'recovery opens exactly one disposable document')
            doc = app.documents()[0]
            check(doc.modified(), 'native recovery restores dirty state')
            check(snapshot(doc) == json.loads((out / 'crash-expected.json').read_text()),
                  'recovery restores dimensions/profile/layer order/visibility/opacity/all layer pixels/projection')
            suggested = Path(doc.fileName())
            check(not suggested.exists() and Path(os.environ['HOME']) in suggested.parents,
                  'unnamed recovery suggests a new target inside the disposable profile')
            write(out / 'recovery-filename.json', {'suggested': str(suggested)})
            if phase != 'recover':
                self.identity_scenario(doc)
                return self.finish(app, w)
            continued = stroke(doc, w, 'continued after crash recovery', offset=25)
            write(out / 'continued-expected.json', continued)
            self.cancel_prompts(doc, w)
            self.save_and_fail(doc, w)
        elif phase in ('clean-restart', 'saved-reopen', 'ordinary-preservation'):
            check(not self.recovery_seen, phase + ': saved drawing opens without a recovery prompt')
            doc = app.documents()[0]
            check(not doc.modified(), 'saved continued drawing reopens clean')
            check(snapshot(doc) == json.loads((out / 'saved-expected.json').read_text()),
                  'clean restart preserves every continued layer/projection pixel')
            if phase == 'ordinary-preservation':
                self.identity_scenario(doc)
        else:
            check(not app.documents(), phase + ': no disposable document opened')
            if phase == 'cancel-named-recovery':
                check(self.named_recovery_seen, 'ordinary distinct named-autosave behavior retained')
            if phase == 'discard-clean-restart':
                check(not self.recovery_seen, 'Discard All does not reappear on next restart')
        self.finish(app, w)

    def finish(self, app, w):
        for doc in app.documents():
            check(not doc.modified(), 'successful test exits without discarding dirty artwork')
            check(doc.close(), 'clean test document closes successfully')
        check(w.close(), 'clean test window close is accepted')
        write(out / (phase + '.json'), {'phase': phase, 'status': 'passed', 'checks': checks,
                                      'recovery_seen': self.recovery_seen, 'recovery_rows': self.recovery_rows})
        # Some native tool/tooltip windows keep Qt's event loop alive even after
        # the main window closes. All tested documents are already clean/closed.
        QTimer.singleShot(0, QApplication.instance().quit)


class PaintWatch(QObject):
    def __init__(self, probe):
        super().__init__()
        self.probe = probe

    def eventFilter(self, obj, event):
        if (event.type() == QEvent.Paint and isinstance(obj, QWidget)
                and (obj.objectName() == 'skrita_empty_shell' or
                     (obj.metaObject().className() == 'KisMainWindow' and
                      obj.findChild(QWidget, 'skrita_empty_shell') is not None))):
            self.probe.painted = True
        return False


Krita.instance().addExtension(Probe(Krita.instance()))
