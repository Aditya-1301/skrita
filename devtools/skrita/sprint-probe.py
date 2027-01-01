# SPDX-License-Identifier: GPL-2.0-or-later
"""Disposable PyKrita checks loaded only by verify-sprint.py."""
import hashlib
import json
import math
import os
from pathlib import Path
import statistics
import struct
import zlib
import sys
import time
import traceback
import xml.etree.ElementTree as ET
import zipfile

from krita import Extension, InfoObject, Krita
from PyQt5.QtCore import QByteArray, QObject, QSettings, QEvent, QPoint, QPointF, Qt, QTimer
from PyQt5.QtGui import QImage, QMouseEvent
from PyQt5.QtTest import QTest
from PyQt5.QtWidgets import (QAction, QApplication, QDialogButtonBox, QFileDialog,
                             QLineEdit, QMessageBox, QSpinBox, QToolButton, QTreeView, QWidget)

out = Path('/out')
phase = os.environ['SKRITA_PHASE']
app = Krita.instance()
sys.path.insert(0, '/src/plugins/extensions/skrita/layers/tests')


def snapshot(doc):
    def pixels(node):
        return hashlib.sha256(bytes(node.pixelData(0, 0, doc.width(), doc.height()))).hexdigest()
    def describe(node):
        return [node.name(), node.type(), node.visible(), node.opacity(), pixels(node),
                [describe(child) for child in node.childNodes()]]
    return dict(profile=doc.colorProfile(), pixels=pixels(doc),
                layers=[describe(n) for n in doc.rootNode().childNodes()])


def check_new_drawing(doc):
    # Paper belongs to the projection. Painting or erasing must only affect ink.
    layers = doc.rootNode().childNodes()
    assert len(layers) == 1 and layers[0].type() == 'paintlayer'
    ink = layers[0]
    assert ink.name() == 'Layer 1' and ink.uniqueId() == doc.activeNode().uniqueId()
    assert not ink.locked()
    assert not any(bytes(ink.pixelData(0, 0, doc.width(), doc.height()))[3::4])
    assert doc.backgroundColor().getRgb() == (255, 255, 255, 255)
    assert bytes(doc.pixelData(0, 0, 1, 1)) == bytes([255, 255, 255, 255])
    print('PASS one transparent paint layer on white canvas paper', flush=True)


def check_formats(w):
    """Round-trip native exports and import independent fixtures from the checkout."""
    file_command(w, 'file_new')
    yield 900
    doc = app.activeDocument()
    check_new_drawing(doc)
    width, height = doc.width(), doc.height()
    base = doc.activeNode()
    base.setPixelData(bytes([61, 127, 193, 255]) * width * height, 0, 0, width, height)
    ink = doc.createNode('Ink', 'paintlayer')
    doc.rootNode().addChildNode(ink, None)
    ink.setPixelData(bytes([211, 81, 47, 255]) * 128 * 96, 64, 48, 128, 96)
    doc.refreshProjection()
    doc.waitForDone()
    doc.setModified(True)
    doc.setBatchmode(True)
    app.setBatchmode(True)
    before = snapshot(doc)
    original = bytes(doc.pixelData(0, 0, width, height))
    assert original[:4] == bytes([61, 127, 193, 255])
    assert bytes(doc.pixelData(80, 60, 1, 1)) == bytes([211, 81, 47, 255])
    name = doc.fileName()
    for ext in ('kra', 'png', 'psd', 'ora', 'tif', 'jpg', 'webp', 'bmp'):
        path = out / ('layered sample.' + ext)
        print('Exporting', ext, flush=True)
        assert doc.exportImage(str(path), InfoObject()), ext
        doc.waitForDone()
        assert doc.modified() and doc.fileName() == name and snapshot(doc) == before
        reopened = app.openDocument(str(path))
        assert reopened, ext
        reopened.waitForDone()
        assert (reopened.width(), reopened.height()) == (width, height)
        assert not reopened.modified()
        data = bytes(reopened.pixelData(0, 0, width, height))
        assert len(data) == len(original)
        error = sum(abs(a - b) for a, b in zip(original, data)) / len(data)
        result = snapshot(reopened)
        print(ext, result['profile'], [n[0] for n in result['layers']], 'mean error', error, flush=True)
        if ext in ('jpg', 'webp'):
            assert error < 4 and data[3::4] == original[3::4], ext
        else:
            assert original == data, ext
        if ext in ('kra', 'ora', 'psd'):
            layers = result['layers']
            if ext != 'kra' and len(layers) == len(before['layers']) + 1:
                # Formats without Krita canvas paper may serialize it as a layer.
                paper = layers[0]
                print('Serialized paper', paper, flush=True)
                assert paper[1:] == ['paintlayer', True, 255, hashlib.sha256(
                    bytes([255]) * width * height * 4).hexdigest(), []], ext
                layers = layers[1:]
            assert layers == before['layers'], (ext, layers, before['layers'])
        if ext == 'kra':
            assert result['profile'] == before['profile']
        reopened.close()
        yield 150
    for source, size in [
        ('psd/tests/data/group_layers.psd', (100, 100)),
        ('psd/tests/data/sources/100x100cmyk8.psd', (100, 104)),
        ('jpeg/tests/data/sources/transform_rotate_test_1.jpg', (20, 20)),
        ('tiff/tests/data/sources/flower-rgb-contig-08.tif', (73, 43)),
        ('webp/tests/data/sources/red.webp', (256, 256)),
    ]:
        fixture = Path('/src/plugins/impex') / source
        path = out / fixture.name
        path.write_bytes(fixture.read_bytes())
        imported = app.openDocument(str(path))
        assert imported, source
        imported.waitForDone()
        assert (imported.width(), imported.height()) == size, source
        assert not imported.modified(), source
        assert imported.rootNode().childNodes()
        if 'cmyk' in source:
            assert imported.colorModel() == 'CMYKA'
            window = app.activeWindow()
            window.addView(imported)
            yield 600
            view = window.activeView()
            assert view.document() == imported
            palette = w.findChild(QAction, 'skrita_show_colour_editor')
            if not palette.isChecked():
                palette.trigger()
            yield 300
            entry = w.findChild(QWidget, 'skrita_colour_selector').findChild(QLineEdit)
            assert entry.isVisible()
            entry.setFocus()
            entry.selectAll()
            QTest.keyClicks(entry, '#00ff00')
            QTest.keyClick(entry, Qt.Key_Return)
            yield 200
            foreground = view.foregroundColor() if hasattr(view, 'foregroundColor') else view.foreGroundColor()
            colour = foreground.colorForCanvas(view.canvas())
            assert colour.green() > max(colour.red(), colour.blue()), colour.name()
            assert not imported.modified()
            print('PASS keyboard foreground on CMYK canvas', colour.name(), flush=True)
        if 'group_layers' in source:
            assert any(n.type() == 'grouplayer' for n in imported.rootNode().childNodes())
        print('PASS import', source, imported.colorModel(), imported.colorProfile(), flush=True)
        imported.close()
        yield 150
        assert path.read_bytes() == fixture.read_bytes()
    assert snapshot(doc) == before and doc.modified()
    doc.setModified(False)
    doc.close()
    yield 500


def check_pressure(w, restored):
    from PyQt5.QtGui import QTabletEvent
    from PyQt5.QtWidgets import QComboBox, QProgressBar

    action = w.findChild(QAction, 'skrita_pen_pressure')
    assert action and action.isEnabled()
    results = []

    def exercise():
        dialog = QApplication.activeModalWidget()
        try:
            choice = dialog.findChild(QComboBox)
            pad = dialog.findChild(QWidget, 'skrita_pressure_pad')
            bars = dialog.findChildren(QProgressBar)
            results.append(choice.currentIndex())
            point = pad.rect().center()
            for kind, pressure, buttons in [(QEvent.TabletPress, .25, Qt.LeftButton),
                                            (QEvent.TabletRelease, 0, Qt.NoButton)]:
                QApplication.sendEvent(pad, QTabletEvent(
                    kind, QPointF(point), QPointF(pad.mapToGlobal(point)), QTabletEvent.Stylus,
                    QTabletEvent.Pen, pressure, 0, 0, 0, 0, 0, Qt.NoModifier, 42, Qt.LeftButton, buttons))
            for index in range(3):
                choice.setCurrentIndex(index)
                results.append([bar.value() for bar in bars])
            choice.setCurrentIndex(1 if not restored else 2)
        finally:
            dialog.reject() if restored else dialog.accept()

    QTimer.singleShot(200, exercise)
    action.trigger()
    assert results == [int(restored), [25, 25], [25, 43], [25, 60]], results
    print('Pressure response', results, flush=True)


def file_command(w, name, path=None):
    menu = next(b.menu() for b in w.findChildren(QToolButton)
                if b.accessibleName() == 'File and workspace')
    action = next(a for a in menu.actions() if a.objectName() == name)
    assert action.isEnabled(), name

    def choose():
        dialog = QApplication.activeModalWidget()
        if name == 'file_new':
            dialog.findChild(QSpinBox, 'skrita_new_width').setValue(512)
            dialog.findChild(QSpinBox, 'skrita_new_height').setValue(384)
            dialog.findChild(QDialogButtonBox).button(QDialogButtonBox.Ok).click()
        else:
            dialog.setDirectory(str(Path(path).parent))
            edit = dialog.findChild(QLineEdit, 'fileNameEdit')
            edit.setFocus()
            edit.selectAll()
            QTest.keyClicks(edit, Path(path).name)
            QTest.keyClick(edit, Qt.Key_Return)

    print('Invoking', name, path, flush=True)
    if name != 'file_save':
        QTimer.singleShot(350, choose)
    action.trigger()


def symmetry(path):
    with zipfile.ZipFile(path) as archive:
        axis = ET.fromstring(archive.read('maindoc.xml')).find('.//{*}MirrorAxis')
        assert axis is not None and axis.find('{*}axisPosition') is not None
        return {child.tag: child.attrib for child in axis}


def seed_duplicates():
    # Two paintbrush presets with different settings and the same display name.
    inventory = json.loads(Path('/src/devtools/skrita-brushes/presets.json').read_text())
    folder = Path(os.environ['SKRITA_PROFILE']) / 'resources/paintoppresets'
    folder.mkdir(exist_ok=True)
    name = 'Skrita ambiguous fixture'
    with zipfile.ZipFile(Path('/src') / inventory['bundle']['path']) as bundle:
        for i, item in enumerate(inventory['presets'][1:3]):
            data = bundle.read(item['bundle_member'])
            start = data.index(b'zTXtpreset') - 4
            end = start + 12 + struct.unpack_from('>I', data, start)[0]
            xml = zlib.decompress(data[start+16:end-4])
            xml = xml.replace(item['resource_name'].encode(), name.encode())
            assert ET.fromstring(xml).get('name') == name
            block = b'zTXtpreset\0\0' + zlib.compress(xml)
            chunk = struct.pack('>I', len(block)-4) + block + struct.pack('>I', zlib.crc32(block))
            (folder / f'fixture-{i}.kpp').write_bytes(data[:start] + chunk + data[end:])
    identity = dict(paintop_id='paintbrush', resource_name=name, replacement=True)
    favourites = [dict(identity, filename=f'fixture-{i}.kpp') for i in range(2)]
    favourites.extend([identity, dict(identity, resource_name='Skrita absent fixture')])
    settings = QSettings()
    settings.setValue('skrita/brushes/favouritesV1', QByteArray(json.dumps(favourites).encode()))
    settings.sync()


class Probe(Extension):
    def setup(self):
        self.started = False

    def createActions(self, window):
        if self.started:
            return
        self.started = True
        self.steps = self.run()
        QTimer.singleShot(1500, self.advance)

    def advance(self):
        try:
            delay = next(self.steps)
        except StopIteration:
            return
        except Exception:
            traceback.print_exc()
            os._exit(1)
        QTimer.singleShot(delay, self.advance)

    def finish(self, success):
        if not success:
            os._exit(1)
        (out / (phase + '.ok')).touch()
        QTimer.singleShot(300, self.window.close)

    def run(self):
        win = app.activeWindow()
        self.window = w = win.qwindow()
        w.resize(1440, 900)
        yield 300
        if phase != 'speed':
            assert 'Skrita' in w.windowTitle() and not w.windowIcon().pixmap(48).isNull()
        if phase == 'formats':
            yield from check_formats(w)
            self.finish(True)
            return
        if phase == 'seed':
            seed_duplicates()
            self.finish(True)
            return
        if phase == 'identity':
            doc = app.createDocument(64, 64, 'Identity', 'RGBA', 'U8', 'sRGB-elle-V2-srgbtrc.icc', 72)
            view = win.addView(doc)
            yield 900
            strip = w.findChild(QWidget, 'skrita_overlay_favourites')
            tiles = [b for b in strip.findChildren(QToolButton, 'skrita_brush_tile')
                     if b.property('brushFavourite')]
            print([(b.text(), b.accessibleName()) for b in tiles], flush=True)
            assert [b.text() for b in tiles] == ['', '', '?', '?']
            for i, tile in enumerate(tiles[:2]):
                assert tile.isEnabled()
                tile.click()
                yield 400
                preset = view.currentBrushPreset()
                assert preset.name() == 'Skrita ambiguous fixture'
                assert preset.filename() == f'fixture-{i}.kpp', preset.filename()
            assert not doc.modified()
            doc.close()
            yield 500
            self.finish(True)
            return
        if phase == 'export':
            doc = app.createDocument(512, 384, 'Export', 'RGBA', 'U8', 'sRGB-elle-V2-srgbtrc.icc', 72)
            win.addView(doc)
            yield 700
            yield from export_checks(w, doc)
            doc.setModified(False)
            doc.close()
            yield 700
            self.finish(True)
            return
        if phase == 'properties':
            sys.path.insert(0, '/src/plugins/extensions/skrita/brushproperties/tests')
            import native_probe
            native_probe.run(production=True)
            return
        if phase == 'groups':
            import groups
            groups.run(out, lambda result: self.finish(result['status'] == 'passed'))
            return
        if phase == 'extras':
            import extras
            result = extras.run(out)
            yield 1500
            assert not app.documents()
            self.finish(result['passed'])
            return
        if phase == 'speed':
            for size, count in [(1920, 8), (4096, 32)]:
                doc = app.createDocument(size, size*9//16, 'Speed', 'RGBA', 'U8',
                                         'sRGB-elle-V2-srgbtrc.icc', 72)
                for n in range(count-1):
                    layer = doc.createNode(str(n), 'paintlayer')
                    doc.rootNode().addChildNode(layer, None)
                    layer.setPixelData(bytes([10, 30, 90, 255])*256**2, n*32, n*16, 256, 256)
                win.addView(doc)
                yield 900
                app.action('skrita_reset_layout').trigger()
                yield 500
                panel = w.findChild(QWidget, 'skrita_overlay_layers')
                tree = panel.findChild(QTreeView)
                assert tree.model().rowCount() == count
                def projection():
                    return hashlib.sha256(bytes(doc.pixelData(0, 0, doc.width(), doc.height()))).digest()
                doc.refreshProjection()
                doc.waitForDone()
                original_layers = [n.uniqueId() for n in doc.rootNode().childNodes()]
                before = projection()
                times = {'Add layer': [], 'Delete layer': []}
                completion = {key: [] for key in times}
                print('Load averages', os.getloadavg(), flush=True)
                for cycle in range(6):
                    for label, delta in [('Add layer', 1), ('Delete layer', 0)]:
                        button = next(b for b in panel.findChildren(QToolButton)
                                      if b.accessibleName() == label)
                        assert button.isEnabled()
                        start = time.monotonic()
                        button.click()
                        yield 0
                        while tree.model().rowCount() != count + delta:
                            assert time.monotonic()-start < 10, label
                            yield 2
                        times[label].append(round((time.monotonic()-start)*1000, 2))
                        # Observe completion only after the UI measurement has ended.
                        doc.waitForDone()
                        completion[label].append(round((time.monotonic()-start)*1000, 2))
                        yield 250
                doc.refreshProjection()
                doc.waitForDone()
                assert original_layers == [n.uniqueId() for n in doc.rootNode().childNodes()]
                assert before == projection()
                for label, values in times.items():
                    print(size, count, label, statistics.median(values),
                          sorted(values)[math.ceil(.95*len(values))-1], flush=True)
                (out / f'{size}.json').write_text(json.dumps(times))
                (out / f'{size}-done.json').write_text(json.dumps(completion))
                doc.setModified(False)
                doc.close()
                yield 500
        else:
            path = str(out / 'drawing.kra')
            if phase == 'write':
                file_command(w, 'file_new')
            else:
                file_command(w, 'file_open', path)
            for _ in range(100):
                yield 200
                doc = app.activeDocument()
                if doc and (phase == 'write' or doc.fileName() == path):
                    break
            assert doc and (doc.width(), doc.height()) == (512, 384)
            drawing_view = win.activeView()
            if phase == 'write':
                check_new_drawing(doc)
            window_menu = w.findChild(QToolButton, 'skrita_window_button')
            controls = {a.objectName(): a for a in window_menu.menu().actions() if a.isCheckable()}
            toolbar = w.findChild(QWidget, 'skrita_overlay_toolbar')
            restored = ('skrita_show_toolbar', 'skrita_show_lagoon', 'skrita_show_brush_puck',
                        'skrita_show_brush_properties')
            if phase == 'read':
                yield 400
                assert window_menu.isVisible()
                assert [controls[key].isChecked() for key in restored] == [False, False, False, True]
                assert w.findChild(QWidget, 'skrita_overlay_brush_properties').isVisible()
                assert w.findChild(QWidget, 'skrita_overlay_colour_puck').isVisible()
                for key in reversed(restored):
                    controls[key].trigger()
                yield 300
                assert toolbar.isVisible() and toolbar.y() == int((out / 'toolbar-y').read_text())
                print('PASS Window preferences survived restart', flush=True)
            check_pressure(w, phase == 'read')
            yield 400
            if phase == 'write':
                group = doc.createNode('Guides', 'grouplayer')
                doc.rootNode().addChildNode(group, None)
                guide = doc.createNode('Hidden guide', 'paintlayer')
                group.addChildNode(guide, None)
                guide.setPixelData(bytes([30, 80, 10, 255])*256, 0, 0, 16, 16)
                group.setVisible(False)
                layer = doc.createNode('Ink', 'paintlayer')
                doc.rootNode().addChildNode(layer, None)
                doc.setActiveNode(layer)
            yield 900
            state = out / 'expected.json'
            if phase == 'read':
                assert snapshot(doc) == json.loads(state.read_text())
                assert not doc.modified()
                assert all(app.action(name).isChecked() for name in
                           ('hmirror_action', 'vmirror_action', 'mirrorX-lock'))
                doc.setBatchmode(True)
                copy = str(out / 'roundtrip.kra')
                assert doc.saveAs(copy)
                doc.waitForDone()
                assert symmetry(path) == symmetry(copy)
                path = copy
                for name in ('hmirror_action', 'vmirror_action'):
                    app.action(name).trigger()
                yield 300
            surface = next(v for v in w.findChildren(QWidget) if v.isVisible() and
                           v.metaObject().className() in ('KisQPainterCanvas','KisOpenGLCanvas2','KisOpenGLCanvas'))
            start = surface.rect().center() + QPoint(0, 30 if phase == 'read' else 0)
            surface.setFocus()
            original = snapshot(doc)['pixels']
            QTest.mouseMove(surface, start)
            yield 150
            QTest.mousePress(surface, Qt.LeftButton, Qt.NoModifier, start)
            for i in range(1, 16):
                pt = start + QPoint(i*3, i)
                QApplication.sendEvent(surface, QMouseEvent(QEvent.MouseMove, QPointF(pt),
                    QPointF(surface.mapToGlobal(pt)), Qt.NoButton, Qt.LeftButton, Qt.NoModifier))
                yield 25
            QTest.mouseRelease(surface, Qt.LeftButton, Qt.NoModifier, pt)
            yield 500
            doc.waitForDone()
            painted = snapshot(doc)['pixels']
            assert painted != original and doc.modified()
            for name, expected in [('edit_undo', original), ('edit_redo', painted)]:
                app.action(name).trigger()
                yield 500
                doc.waitForDone()
                assert snapshot(doc)['pixels'] == expected
            if phase == 'write':
                doc.activeNode().setOpacity(192)
                doc.refreshProjection()
                doc.waitForDone()
                for name in ('hmirror_action', 'vmirror_action', 'mirrorX-lock'):
                    action = app.action(name)
                    if not action.isChecked():
                        action.trigger()
                    assert action.isChecked()
                yield 250
                file_command(w, 'file_save_as', path)
                yield 800
                doc.waitForDone()
                assert doc.fileName() == path and not doc.modified()
                assert doc.activeNode().name() == 'Ink'
                doc.activeNode().setOpacity(176)
                doc.refreshProjection()
                doc.waitForDone()
                doc.setModified(True)
                yield 500
                file_command(w, 'file_save')
                yield 800
                doc.waitForDone()
                assert not doc.modified() and doc.activeNode().opacity() == 176
                state.write_text(json.dumps(snapshot(doc)))
                grip = toolbar.findChild(QToolButton, 'skrita_move_toolbar')
                y = toolbar.y()
                QTest.mousePress(grip, Qt.LeftButton, pos=grip.rect().center())
                QTest.mouseRelease(grip, Qt.LeftButton, pos=grip.rect().center() + QPoint(0, 80))
                assert toolbar.y() == y + 80
                (out / 'toolbar-y').write_text(str(toolbar.y()))
                for key in restored:
                    controls[key].trigger()
                yield 400
                assert window_menu.isVisible()
                assert [controls[key].isChecked() for key in restored] == [False, False, False, True]
            else:
                other = app.createDocument(64, 64, 'Other', 'RGBA', 'U8',
                                           'sRGB-elle-V2-srgbtrc.icc', 72)
                win.addView(other)
                yield 500
                untouched = snapshot(other), other.modified()
                win.showView(drawing_view)
                yield 500
                assert app.activeDocument().fileName() == path
                png = str(out / 'drawing.png')
                assert app.activeDocument().exportImage(png, InfoObject())
                image = QImage(png).convertToFormat(QImage.Format_ARGB32)
                assert (image.width(), image.height()) == (512, 384)
                assert image.constBits().asstring(image.byteCount()) == bytes(doc.pixelData(0,0,512,384))
                assert doc.modified() and doc.fileName() == path
                assert (snapshot(other), other.modified()) == untouched
                other.close()
                yield 500
            doc.setModified(False)
            doc.close()
            yield 500
        self.finish(True)


def export_checks(w, doc):
    file_button = next(b for b in w.findChildren(QToolButton) if b.accessibleName() == 'File and workspace')
    menu = file_button.menu()
    export = next(a for a in menu.actions() if a.objectName() == 'file_export_file')
    recovery = menu.findChild(QAction, 'skrita_recovery_autosave')

    def interval():
        dlg = QApplication.activeModalWidget()
        dlg.findChild(QSpinBox).setValue(5)
        dlg.findChild(QDialogButtonBox).button(QDialogButtonBox.Save).click()

    QTimer.singleShot(250, interval)
    recovery.trigger()
    yield 300
    saved = out / 'manual.kra'
    assert doc.saveAs(str(saved))
    doc.waitForDone()
    original = saved.read_bytes()
    yield 1200  # Let manual Save feedback finish before observing timed recovery.

    class Watch(QObject):
        def eventFilter(self, obj, event):
            if event.type() == QEvent.Show and 'Floating' in obj.metaObject().className():
                notifications.append(obj.metaObject().className())
            return False

    notifications = []
    watch = Watch()
    QApplication.instance().installEventFilter(watch)
    doc.activeNode().setPixelData(bytes([0, 0, 255, 255])*16**2, 0, 0, 16, 16)
    doc.setModified(True)
    doc.refreshProjection()
    doc.waitForDone()
    for _ in range(160):
        if any('recovery copy completed' in v.toolTip() for v in w.findChildren(QWidget)):
            break
        yield 250
    else:
        raise AssertionError('No recovery completion tooltip')
    QApplication.instance().removeEventFilter(watch)
    print("Recovery feedback", notifications, w.windowTitle(), flush=True)
    assert not notifications and 'Modified' in w.windowTitle()
    assert saved.read_bytes() == original and doc.modified()
    print('PASS quiet recovery', flush=True)
    before = snapshot(doc)
    for mode in ('cancel', 'success', 'failure'):
        target = Path('/sys/skrita-unwritable.png') if mode == 'failure' else out / (mode + '.png')
        seen = []
        timer = QTimer()
        timer.setInterval(300)

        def handle():
            modal = QApplication.activeModalWidget()
            if modal is None or modal in seen:
                return
            seen.append(modal)
            print(mode, modal.metaObject().className(), modal.windowTitle(), flush=True)
            if isinstance(modal, QFileDialog):
                if mode == 'cancel':
                    modal.reject()
                else:
                    modal.setDirectory(str(target.parent))
                    edit = modal.findChild(QLineEdit, 'fileNameEdit')
                    edit.setFocus()
                    edit.selectAll()
                    QTest.keyClicks(edit, target.name)
                    print('Selected', modal.selectedFiles(), flush=True)
                    QTimer.singleShot(100, lambda: QTest.keyClick(edit, Qt.Key_Return))
            elif isinstance(modal, QMessageBox):
                print(modal.text(), flush=True)
                modal.reject()
            elif 'PNG' in modal.windowTitle():
                QTimer.singleShot(100, modal.accept)
            else:
                buttons = modal.findChild(QDialogButtonBox)
                if buttons and buttons.button(QDialogButtonBox.Ok):
                    QTimer.singleShot(100, buttons.button(QDialogButtonBox.Ok).click)
                else:
                    modal.reject()

        timer.timeout.connect(handle)
        timer.start()
        export.trigger()
        yield 1000
        if mode == 'success':
            for _ in range(60):
                if target.exists() and not QImage(str(target)).isNull():
                    break
                yield 200
        doc.waitForDone()
        timer.stop()
        assert seen and isinstance(seen[0], QFileDialog)
        assert snapshot(doc) == before and doc.modified() and doc.fileName() == str(saved)
        if mode == 'success':
            image = QImage(str(target)).convertToFormat(QImage.Format_ARGB32)
            assert (image.width(), image.height()) == (512, 384)
            assert image.constBits().asstring(image.byteCount()) == bytes(doc.pixelData(0,0,512,384))
        else:
            assert not target.exists()
            if mode == 'failure':
                assert any(isinstance(d, QMessageBox) for d in seen)
        print('PASS export', mode, flush=True)


app.addExtension(Probe(app))
