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
    from krita import Krita, Extension
    from PyQt5.QtCore import QCoreApplication, QEvent, QPointF, QTimer
    from PyQt5.QtWidgets import QAction, QApplication, QDialog, QLineEdit, QPushButton, QToolButton, QWidget
    from PyQt5.QtTest import QTest
    from PyQt5.QtGui import QMouseEvent
    from PyQt5.QtCore import Qt, QPoint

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
            if code:
                os._exit(code)  # Only the disposable probe, possibly with an open document.
            QTimer.singleShot(500, lambda: Krita.instance().action('file_quit').trigger())

        def run(self, app, window, group):
            try:
                host = window.qwindow()
                # Xvfb has no window manager to assign focus on show.
                host.activateWindow()
                QApplication.setActiveWindow(host)
                host.resize(1440, 900)
                app.action("skrita_reset_layout").trigger()
                QTest.qWait(200)

                def action(name):
                    result = host.findChild(QAction, name) or app.action(name)
                    check(result is not None, 'action exists: ' + name)
                    return result

                doc = app.createDocument(256, 192, 'Canvas tools probe', 'RGBA', 'U8', '', 120.0)
                # The default Background has an opaque default pixel. Clearing
                # a finite rectangle on it leaves the document bounds in its
                # extent. Use a transparent paint node for geometric assertions.
                ink = doc.createNode('Ink', 'paintlayer')
                doc.rootNode().addChildNode(ink, None)
                ink.setPixelData(bytes([10, 20, 80, 255]) * 40 * 40, 20, 20, 40, 40)
                doc.refreshProjection()
                doc.waitForDone()
                window.addView(doc)
                # Finish deferred node activation before dispatching tool actions.
                doc.setActiveNode(ink)
                QTest.qWait(350)
                check(doc.activeNode().uniqueId() == ink.uniqueId() and ink.bounds().width() == 40,
                      "fixture paint layer activated with known bounds")
                pump()
                check(group.width() <= 370 and group.height() == 44, 'toolbar size budget')
                check(group.isEnabled(), 'controls enabled with document')
                view = window.activeView()
                canvas = view.canvas()
                brush = host.findChild(QWidget, 'skrita_overlay_brush_puck')
                view.setPaintingOpacity(1.0)
                start, size = brush.pos(), view.brushSize()
                QTest.mousePress(brush, Qt.LeftButton, Qt.NoModifier, QPoint(54, 80))
                QTest.mouseRelease(brush, Qt.LeftButton, Qt.NoModifier, QPoint(54, 160))
                QTest.qWait(150)
                check(abs(view.paintingOpacity() - .6) < .01 and brush.pos() == start
                      and view.brushSize() == size and ink.opacity() == 255,
                      'dragging opacity changes only brush opacity')
                view.setPaintingOpacity(1.0)
                from PyQt5.QtWidgets import QDoubleSpinBox
                view.setBrushSize(.5)
                QTest.mouseClick(brush, Qt.LeftButton)
                QTest.qWait(80)
                opacity = next(w for w in host.findChildren(QDoubleSpinBox)
                               if w.isVisible() and w.accessibleName() == 'Opacity percent')
                opacity.setValue(75)
                QTest.keyClick(opacity, Qt.Key_Return)
                check(abs(view.brushSize() - .5) < .01 and abs(view.paintingOpacity() - .75) < .01,
                      'editing opacity preserves a subpixel brush')
                view.setPaintingOpacity(1.0)
                view.setBrushSize(size)
                colour = host.findChild(QWidget, 'skrita_overlay_colour_puck')
                colour.findChild(QPushButton).click()
                entry = host.findChild(QWidget, 'skrita_colour_selector').findChild(QLineEdit)
                entry.setFocus()
                entry.selectAll()
                QTest.keyClick(entry, Qt.Key_S)
                check(entry.text() == 's', 'S remains text in a colour entry')
                entry.setText('#ed2200')
                canvas.setZoomLevel(1.1)
                QTest.qWait(200)
                check(entry.text() == '#ed2200', 'zoom preserves pending foreground entry')
                QTest.keyClick(entry, Qt.Key_Return)
                QTest.qWait(150)
                foreground = view.foregroundColor() if hasattr(view, 'foregroundColor') else view.foreGroundColor()
                check(abs(foreground.components()[2] - 237/255) < .01, 'Return applies the chosen foreground')

                face = colour.findChild(QPushButton)
                def adjust(dx, dy):
                    QTest.mousePress(face, Qt.LeftButton, Qt.NoModifier, QPoint(53, 53))
                    QTest.mouseRelease(face, Qt.LeftButton, Qt.NoModifier, QPoint(53+dx, 53+dy))
                    QTest.qWait(80)
                    color = view.foregroundColor() if hasattr(view, 'foregroundColor') else view.foreGroundColor()
                    return color.components()

                QTest.mousePress(face, Qt.LeftButton, Qt.NoModifier, QPoint(53, 53))
                QTest.mouseMove(face, QPoint(53, 17), 50)
                QTest.keyClick(face, Qt.Key_Escape)
                QTest.mouseRelease(face, Qt.LeftButton, Qt.NoModifier, QPoint(53, 17))
                restored = view.foregroundColor() if hasattr(view, 'foregroundColor') else view.foreGroundColor()
                check(restored.components() == foreground.components() and not entry.isVisible(),
                      'Escape restores colour and consumes the cancelled drag release')
                light = adjust(0, -32)
                check(light[0] > .1 and not entry.isVisible(), 'vertical colour drag lightens without opening editor')
                muted = adjust(-48, 0)
                check(muted[2]-muted[0] < light[2]-light[0], 'horizontal colour drag reduces saturation')
                check(adjust(48, 0)[2] > muted[2], 'rightward colour drag restores saturation')
                check(adjust(0, 32)[0] < .02, 'downward colour drag darkens')
                QTest.mouseClick(face, Qt.LeftButton)
                wheel = host.findChild(QWidget, 'skrita_colour_wheel')
                check(wheel.isVisible(), 'tap opens colour wheel')
                for y, expected in [(50, '#ffffff'), (190, '#000000')]:
                    QTest.mouseClick(wheel, Qt.LeftButton, Qt.NoModifier, QPoint(120, y))
                    check(entry.text().lower() == expected, 'diamond selects ' + expected)
                QTest.keyClick(wheel, Qt.Key_Escape)
                check(not entry.isVisible(), 'Escape closes colour wheel')
                pucks = action('skrita_toggle_brush_puck')
                for name, target, other in [('brush', brush, colour), ('colour', colour, brush)]:
                    item = action('skrita_show_' + name + '_puck')
                    item.parent().aboutToShow.emit()
                    check(item.isChecked(), name + ' menu reflects visible puck')
                    item.trigger()
                    check(target.isHidden() and other.isVisible() and not pucks.isChecked(), name + ' hides independently')
                    if name == 'colour':
                        QTest.mousePress(brush, Qt.LeftButton, Qt.NoModifier, QPoint(54, 98))
                        QTest.mouseRelease(brush, Qt.LeftButton, Qt.NoModifier, QPoint(54, 102))
                        check(not pucks.isChecked(), 'moving one puck preserves partial visibility')
                    pucks.trigger()
                    check(target.isVisible() and other.isVisible(), 'main button restores both pucks')
                pucks.trigger()
                check(brush.isHidden() and colour.isHidden(), 'main button hides both pucks')
                pucks.trigger()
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

                for name in ['hmirror_action', 'vmirror_action']:
                    if action(name).isChecked():
                        action(name).trigger()
                if canvas.mirror():
                    flip.trigger()
                canvas.setRotation(0)
                canvas.setZoomLevel(2.0)
                canvas.setPreferredCenter(QPointF(128, 96))
                QTest.qWait(300)
                surface = next(w for w in host.findChildren(QWidget) if w.isVisible()
                               and w.metaObject().className() in ('KisQPainterCanvas', 'KisOpenGLCanvas2'))
                surface.setFocus(Qt.MouseFocusReason)
                presets = app.resources('preset')
                pair = [next(v for k, v in presets.items() if label in k)
                        for label in ('Basic-1', 'Basic-5 Size')]
                for preset in pair:
                    view.setCurrentBrushPreset(preset)
                    QTest.qWait(120)
                host.activateWindow()
                QApplication.setActiveWindow(host)
                surface.setFocus(Qt.MouseFocusReason)
                QTest.qWait(100)
                check(surface.hasFocus(), 'canvas has keyboard focus')
                for preset in pair:
                    QTest.keyClick(surface, Qt.Key_S)
                    QTest.qWait(120)
                    check(view.currentBrushPreset().name() == preset.name(),
                          'S swaps back to ' + preset.name())
                lasso = group.findChild(QToolButton, 'skrita_lasso_button')
                transform = group.findChild(QToolButton, 'skrita_transform_button')

                def puck():
                    return next((w for w in host.findChildren(QWidget, 'skrita_transform_puck') if w.isVisible()), None)

                def draw(target, points):
                    QTest.mousePress(target, Qt.LeftButton, Qt.NoModifier, points[0])
                    for pt in points[1:]:
                        QApplication.sendEvent(target, QMouseEvent(
                            QEvent.MouseMove, QPointF(pt), QPointF(target.mapToGlobal(pt)),
                            Qt.NoButton, Qt.LeftButton, Qt.NoModifier))
                        # Selection tools coalesce moves within a display tick.
                        QTest.qWait(35)
                    QTest.mouseRelease(target, Qt.LeftButton, Qt.NoModifier, points[-1])
                    QTest.qWait(250)

                def select(rectangle):
                    if rectangle:
                        group.findChild(QToolButton, 'skrita_rectangle_button').click()
                    else:
                        lasso.click()
                    QTest.qWait(250)
                    check(host.findChild(QDialog, 'skrita_canvas_tool_options') is None, 'no tool options dialog')
                    check(puck() is None, 'selection waits for an outline')
                    view = window.activeView()
                    def pt(x, y):
                        return view.flakeToCanvasTransform().map(
                            view.flakeToImageTransform().inverted()[0].map(QPointF(x, y))).toPoint()
                    # Deliver Enter before the first press after a captured
                    # gesture on a palette. sendEvent alone bypasses it.
                    QApplication.setActiveWindow(host)
                    surface.setFocus(Qt.MouseFocusReason)
                    QTest.mouseMove(lasso, lasso.rect().center(), 40)
                    QTest.mouseMove(surface, pt(10,10), 40)
                    QTest.qWait(120)
                    draw(surface, [pt(10, 10), pt(70, 70)] if rectangle else [
                        pt(10, 10), pt(70, 10), pt(70, 70), pt(10, 70), pt(10, 10)])
                    for _ in range(40):
                        QTest.qWait(75)
                        if puck() is not None:
                            break
                    if doc.selection() is None and os.environ.get('SKRITA_CAPTURE_PUCK'):
                        host.grab().save(str(output / 'selection-failed.png'))
                        print("Selection state", lasso.isChecked(), pt(10,10), pt(70,70),
                              surface.hasFocus(), QWidget.mouseGrabber(), flush=True)
                    check(doc.selection() is not None, 'real selection on canvas')
                    check(transform.isChecked() and puck() is not None,
                          ('rectangle' if rectangle else 'lasso') + ' opens Quick Transform')
                    return puck()

                from PyQt5.QtWidgets import QSlider
                from krita import Selection
                fill = host.findChild(QToolButton, 'skrita_fill')
                check(fill is not None and fill.isVisible() and not fill.icon().isNull(),
                      'Fill is visible with a bucket icon')
                QTest.mouseClick(fill, Qt.LeftButton)
                QTest.qWait(200)
                check(fill.isChecked(), 'Fill shows the active tool')
                fill.menu().popup(fill.mapToGlobal(QPoint(0, fill.height())))
                QTest.qWait(80)
                check(fill.menu().isVisible(), 'Fill options open beside the toolbar')
                if os.environ.get('SKRITA_CAPTURE_PUCK'):
                    host.grab().save(str(output / 'fill-toolbar.png'))
                    fill.menu().grab().save(str(output / 'fill-menu.png'))
                fill.menu().hide()
                tolerance = fill.menu().findChild(QSlider, 'skrita_fill_tolerance')
                sample = action('skrita_fill_all_layers')
                check(sample.isEnabled() and tolerance.isEnabled(), 'Fill options are connected')
                tolerance.setValue(10)
                if sample.isChecked():
                    sample.trigger()
                fill.menu().aboutToShow.emit()
                check(tolerance.value() == 10 and not sample.isChecked(), 'Fill remembers tolerance and sampling')

                def flood():
                    pt = view.flakeToCanvasTransform().map(
                        view.flakeToImageTransform().inverted()[0].map(QPointF(34, 34))).toPoint()
                    QApplication.setActiveWindow(host)
                    surface.setFocus(Qt.MouseFocusReason)
                    QTest.mouseMove(fill, fill.rect().center(), 40)
                    QTest.mouseMove(surface, pt, 40)
                    QTest.qWait(120)
                    QTest.mouseClick(surface, Qt.LeftButton, Qt.NoModifier, pt)
                    QTest.qWait(400)
                    doc.waitForDone()

                selection = Selection()
                selection.select(25, 25, 65, 24, 255)
                doc.setSelection(selection)
                QTest.qWait(200)
                flood()
                def pixel(node, x, y):
                    return bytes(node.pixelData(x, y, 1, 1))
                filled = pixel(ink, 34, 34)
                check(filled[2] > 215 and filled[0] < 15 and filled[3] == 255,
                      'Fill paints the selected foreground')
                check(pixel(ink, 21, 34) == bytes([10, 20, 80, 255]) and pixel(ink, 68, 34)[3] == 0,
                      'Fill respects selection and contiguous edges')
                action('edit_undo').trigger()
                QTest.qWait(300)
                doc.waitForDone()
                check(pixel(ink, 34, 34) == bytes([10, 20, 80, 255]), 'one undo restores the filled region')
                action('deselect').trigger()
                QTest.qWait(250)
                overlay = doc.createNode('Fill test', 'paintlayer')
                doc.rootNode().addChildNode(overlay, ink)
                doc.setActiveNode(overlay)
                QTest.qWait(300)
                sample.trigger()
                flood()
                check(pixel(overlay, 34, 34) == filled and pixel(overlay, 68, 34)[3] == 0
                      and pixel(ink, 34, 34) == bytes([10, 20, 80, 255]),
                      'Sample all layers reads underlying edges and writes only to active layer')
                sample.trigger()
                tile = next(w for w in host.findChildren(QToolButton, 'skrita_brush_tile')
                            if w.isVisible() and w.isEnabled() and not w.icon().isNull())
                tile.click()
                QTest.qWait(150)
                check(not fill.isChecked(), 'choosing a brush exits Fill')
                fill.click()
                QTest.qWait(100)
                check(fill.isChecked(), 'Fill reactivates after selecting a brush')
                tile.click()
                QTest.qWait(100)
                check(not fill.isChecked(), 'reselecting the current brush also exits Fill')
                action('KritaShape/KisToolBrush').trigger()
                doc.setActiveNode(ink)
                overlay.remove()
                QTest.qWait(300)
                check(not fill.isChecked(), 'Draw clears active Fill indicator')
                control = select(False)
                if os.environ.get('SKRITA_CAPTURE_PUCK'):
                    host.grab().save(str(output / 'transform.png'))
                for name in ('layers', 'favourites', 'brush_puck', 'colour_puck'):
                    overlay = host.findChild(QWidget, 'skrita_overlay_' + name)
                    if overlay and overlay.isVisible():
                        check(not overlay.rect().contains(overlay.mapFromGlobal(control.mapToGlobal(QPoint(147,18)))),
                              'checkmark clear of ' + name)
                # A canvas tap relocates just the puck, keeping small artwork visible.
                QTest.mouseClick(surface, Qt.LeftButton, Qt.NoModifier, surface.rect().center())
                QTest.qWait(100)
                check((control.geometry().center() - surface.rect().center()).manhattanLength() < 6,
                      'reposition puck independently')
                for start, end in [((82,82),(82,22)), ((82,36),(132,36)), ((82,130),(34,82))]:
                    draw(control, [QPoint(*start), QPoint(*end)])
                    check(puck() is control, 'scale, stretch and rotate share one transaction')
                QTest.keyClick(surface, Qt.Key_Escape)
                QTest.qWait(400)
                doc.waitForDone()
                check(puck() is None, 'Escape closes the puck')
                check(not transform.isChecked(), 'Escape returns to drawing')
                check(hashlib.sha256(bytes(doc.pixelData(0, 0, 256, 192))).hexdigest() == digest,
                      'cancel restores pixels')
                action('deselect').trigger()
                doc.waitForDone()
                QTest.qWait(300)
                control = select(True)
                start = QPoint(153, 82)
                QTest.mousePress(control, Qt.LeftButton, Qt.NoModifier, start)
                QTest.mouseRelease(control, Qt.LeftButton, Qt.NoModifier, start + QPoint(120, 0))
                QTest.qWait(350)
                if os.environ.get('SKRITA_CAPTURE_PUCK'):
                    host.grab().save(str(output / 'move.png'))
                QTest.mouseClick(control, Qt.LeftButton, Qt.NoModifier, QPoint(147, 18))
                QTest.qWait(500)
                doc.waitForDone()
                check(puck() is None and not transform.isChecked(), 'checkmark applies and exits')
                def pixel(x, y):
                    return bytes(doc.activeNode().pixelData(x, y, 1, 1))
                check(pixel(40,40)[3] == 0 and pixel(100,40) == bytes([10, 20, 80, 255]),
                      'move changes actual pixels')
                action('edit_undo').trigger()
                doc.waitForDone()
                QTest.qWait(400)
                check(hashlib.sha256(bytes(doc.pixelData(0, 0, 256, 192))).hexdigest() == digest,
                      'undo restores original pixels')
                action('deselect').trigger()
                doc.waitForDone()
                QTest.qWait(250)
                transform.click()
                QTest.qWait(700)
                check(puck() is not None, 'whole-layer Quick Transform')
                draw(puck(), [QPoint(82,82), QPoint(82,-38)])
                QTest.keyClick(surface, Qt.Key_Return)
                QTest.qWait(500)
                doc.waitForDone()
                check(puck() is None and abs(ink.bounds().width()-80) <= 3 and abs(ink.bounds().height()-80) <= 3, 'Enter applies 200% scale')
                action('edit_undo').trigger()
                doc.waitForDone()
                QTest.qWait(300)
                transform.click()
                QTest.qWait(600)
                draw(puck(), [QPoint(82,36), QPoint(202,36)])
                draw(puck(), [QPoint(82,130), QPoint(34,82)])
                QTest.keyClick(surface, Qt.Key_Return)
                QTest.qWait(500)
                doc.waitForDone()
                bounds = ink.bounds()
                if os.environ.get('SKRITA_CAPTURE_PUCK'):
                    host.grab().save(str(output / 'rotated.png'))
                check(abs(bounds.width()-40) <= 3 and abs(bounds.height()-80) <= 3,
                      'horizontal stretch followed by a quarter turn doubles height')
                doc.setModified(False)
                doc.close()
                pump()
                self.finish(0)
            except Exception:
                (output / 'traceback.txt').write_text(traceback.format_exc())
                self.finish(1)

    Krita.instance().addExtension(Probe(Krita.instance()))
