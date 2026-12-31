"""Disposable PyKrita extension: exercise production widgets, never replace them."""
import hashlib
import json
import os
from pathlib import Path
import traceback

from krita import Krita, Extension
from PyQt5.QtCore import QCoreApplication, QEvent, QObject, QPoint, QSettings, Qt, QTimer
from PyQt5.QtTest import QTest
from PyQt5.QtWidgets import (QAction, QApplication, QComboBox, QDockWidget, QLabel,
                             QLineEdit, QListView, QToolBar, QToolButton, QWidget)

OUT = Path(os.environ['SKRITA_TEST_OUTPUT'])
PHASE = os.environ['SKRITA_TEST_PHASE']
report = {'passed': False, 'checks': []}


def check(value, name, **details):
    report['checks'].append(dict(name=name, passed=bool(value), **details))
    print(('PASS ' if value else 'FAIL ') + name + ' ' + str(details), flush=True)
    if not value:
        raise AssertionError(name)


def pump():
    for _ in range(3):
        QApplication.processEvents()
        QCoreApplication.sendPostedEvents(None, QEvent.DeferredDelete)
    QTest.qWait(40)


def click(widget, point=None):
    check(widget is not None and widget.isVisible() and widget.isEnabled(),
          'pointer target is visible and enabled: ' + (widget.objectName() if widget else 'missing'))
    point = widget.rect().center() if point is None else point
    hit = QApplication.widgetAt(widget.mapToGlobal(point))
    # Native canvas messages are input-transparent windows, but widgetAt can
    # still return them. Let their normal fade finish before checking the hit.
    waited = 0
    while hit is not None and hit.window().windowFlags() & Qt.WindowTransparentForInput and waited < 6000:
        QTest.qWait(50)
        QApplication.processEvents()
        waited += 50
        hit = QApplication.widgetAt(widget.mapToGlobal(point))
    def widget_path(item):
        result = []
        while item is not None:
            result.append((item.metaObject().className(), item.objectName(),
                           item.geometry().getRect()))
            item = item.parentWidget()
        return result
    reaches = hit == widget or (hit is not None and widget.isAncestorOf(hit))
    details = dict(hit=hit.objectName() if hit else None, point=(point.x(), point.y()),
                   transparent_message_wait_ms=waited)
    if not reaches:
        details.update(hit_path=widget_path(hit), target_path=widget_path(widget))
    check(reaches, 'real pointer reaches ' + widget.metaObject().className(), **details)
    QTest.mouseClick(widget, Qt.LeftButton, Qt.NoModifier, point)
    pump()


def saved_favourites():
    value = QSettings().value('skrita/brushes/favouritesV1')
    if value is None:
        return None
    return json.loads(value if isinstance(value, str) else bytes(value).decode())


def preset():
    resource = Krita.instance().activeWindow().activeView().currentBrushPreset()
    return resource.name(), resource.filename()


def pixels(doc):
    return hashlib.sha256(bytes(doc.pixelData(0, 0, doc.width(), doc.height()))).hexdigest()


class OrderCounter(QObject):
    def __init__(self):
        super().__init__()
        self.count = 0

    def eventFilter(self, obj, event):
        if event.type() == QEvent.ZOrderChange:
            self.count += 1
        return False


class Probe(Extension):
    def setup(self):
        self.started = False

    def createActions(self, window):
        if not self.started:
            self.started = True
            QTimer.singleShot(2500, self.run)

    def run(self):
        app = Krita.instance()
        win = app.activeWindow()
        w = win.qwindow()
        try:
            w.resize(1440, 900)
            w.move(0, 0)
            w.show()
            w.activateWindow()
            doc = app.createDocument(320, 240, 'Disposable brush regression', 'RGBA', 'U8',
                                     'sRGB-elle-V2-srgbtrc.icc', 72)
            doc.setBatchmode(True)
            ink = doc.createNode('Disposable test ink', 'paintlayer')
            doc.rootNode().addChildNode(ink, None)
            doc.setActiveNode(ink)
            win.addView(doc)
            app.setActiveDocument(doc)
            doc.setActiveNode(ink)
            QTest.qWait(1200)
            doc.setModified(False)
            baseline = pixels(doc)
            reset = app.action('skrita_reset_layout')
            check(reset is not None, 'production layout reset action exists')
            if PHASE == 'library':
                reset.trigger()
                pump()
            strip = w.findChild(QWidget, 'skrita_overlay_favourites')
            lib = w.findChild(QWidget, 'skrita_overlay_brush_library')
            panel = w.findChild(QWidget, 'skrita_overlay_brush_properties')
            check(all(x is not None for x in (strip, lib, panel)), 'real strip, library and Properties exist')
            opener = strip.findChild(QToolButton, 'skrita_brush_library_button')
            prop = strip.findChild(QToolButton, 'skrita_brush_properties_button')
            close_prop = panel.findChild(QToolButton, 'skrita_brush_properties_close')
            categories = strip.findChild(QComboBox, 'skrita_brush_categories')
            pin = strip.findChild(QToolButton, 'skrita_pin_brush_category')
            previous = strip.findChild(QToolButton, 'skrita_brush_previous_page')
            following = strip.findChild(QToolButton, 'skrita_brush_next_page')
            grip = strip.findChild(QToolButton, 'skrita_brush_resize_grip')
            indicator = w.findChild(QToolButton, 'skrita_current_brush_indicator')
            toggle = strip.findChild(QAction, 'skrita_toggle_favourites')
            tiles = lambda: [b for b in strip.findChildren(QToolButton, 'skrita_brush_tile')
                             if b.property('brushFavourite')]
            visible_tiles = lambda: [b for b in strip.findChildren(QToolButton, 'skrita_brush_tile')
                                     if b.isVisible()]
            def resize_by(delta, cancel=False):
                start_geometry = strip.geometry()
                start = grip.rect().center()
                target = grip.mapToGlobal(start) + delta
                check(QApplication.widgetAt(grip.mapToGlobal(start)) == grip,
                      'real pointer reaches visible resize corner')
                QTest.mousePress(grip, Qt.LeftButton, Qt.NoModifier, start)
                QTest.mouseMove(grip, grip.mapFromGlobal(target), 20)
                pump()
                if cancel:
                    QTest.keyClick(grip, Qt.Key_Escape)
                QTest.mouseRelease(grip, Qt.LeftButton, Qt.NoModifier, grip.mapFromGlobal(target))
                pump()
                if cancel:
                    check(strip.geometry() == start_geometry and QWidget.mouseGrabber() is None,
                          'Escape restores palette geometry and releases resize capture')
            def reveal_favourite(tile):
                categories.setCurrentIndex(0)
                pump()
                while previous.isEnabled():
                    click(previous)
                for _ in range(len(tiles()) + 1):
                    if tile.isVisible() and QApplication.widgetAt(tile.mapToGlobal(tile.rect().center())) == tile:
                        return
                    if not following.isEnabled():
                        break
                    click(following)
                check(False, 'favourite can be reached with real page control')

            def show_favourites():
                if strip.isHidden():
                    toggle = strip.findChild(QAction, 'skrita_toggle_favourites')
                    check(toggle is not None, 'production favourites toggle exists')
                    toolbar = w.findChild(QToolBar, 'skrita_compact_toolbar')
                    click(toolbar.widgetForAction(toggle))
                    check(strip.isVisible(), 'toolbar reopens favourites')

            show_favourites()
            check(all(x is not None for x in (categories, pin, previous, following, grip, indicator)),
                  'real category, page, resize and persistent current-brush controls exist')
            check(toggle.isCheckable() and toggle.isChecked(), 'palette toolbar toggle reflects visible palette')
            check(indicator.isVisible() and not indicator.icon().isNull()
                  and indicator.property('currentBrushName') == preset()[0],
                  'toolbar displays native current preset name and thumbnail')
            check(opener.text() == 'Brush Library' and opener.accessibleName() == 'Brush Library',
                  'labelled library control is discoverable')
            check(not lib.isWindow() and lib.parentWidget() == strip.parentWidget(),
                  'library is a sibling child overlay')
            check(not lib.isVisible() and not panel.isVisible(), 'library and Properties start closed')
            check(prop.isEnabled(), 'real registered Properties action enables strip control')
            properties_action = app.action('skrita_open_brush_properties')
            check(properties_action is not None, 'production Properties action exists')
            activations = []
            properties_action.triggered.connect(lambda: activations.append(True))

            def properties_open(before, close=True):
                check(len(activations) == before + 1 and panel.isVisible() and not lib.isVisible(),
                      'production Properties opens once and closes library')
                check(not opener.isChecked(), 'Properties synchronizes library opener')
                label = panel.findChild(QLabel, 'skrita_brush_properties_preset')
                check(label is not None and preset()[0] in label.text(), 'Properties displays actual current preset')
                if close:
                    click(close_prop)
                    check(not panel.isVisible(), 'real Properties close control hides panel')

            chooser = lib.findChild(QWidget, 'skrita_library_chooser')
            grid = chooser.findChild(QListView, 'ResourceItemview')
            model = grid.model()
            add = lib.findChild(QToolButton, 'skrita_add_brush_favourite')
            if PHASE == 'library':
                check(len(tiles()) == 8 and saved_favourites() is None, 'fresh profile has eight default favourites')
                click(opener)
                check(lib.isVisible() and opener.isChecked(), 'library opens on actual header click')
                check(grid.isVisible() and grid.viewMode() == QListView.IconMode and model.rowCount() > 100,
                      'native installed thumbnail grid is populated', installed=model.rowCount())
                check(lib.parentWidget().rect().contains(lib.geometry()), 'large library fits overlay parent')
                original = preset()
                initial = saved_favourites()
                count = model.rowCount()
                search = next(e for e in chooser.findChildren(QLineEdit) if e.isVisible())
                combo = chooser.findChildren(QComboBox)[0]
                combo.showPopup()
                pump()
                check(lib.isVisible() and QApplication.activePopupWidget() is not None,
                      'native category popup remains above library')
                QTest.keyClick(QApplication.activePopupWidget(), Qt.Key_Escape)
                pump()
                check(lib.isVisible() and QApplication.activePopupWidget() is None
                      and not combo.view().isVisible(), 'Escape dismisses category popup only')
                combo.setCurrentIndex(2)
                pump()
                check(model.rowCount() < count and preset() == original, 'category filters without selecting a brush')
                native_tag_url = combo.currentData(Qt.UserRole + 1)
                native_tag_count = model.rowCount()
                native_tag_names = {model.index(i, 0).data(Qt.UserRole + 2) for i in range(model.rowCount())}
                compact_index = categories.findData(native_tag_url)
                check(compact_index > 0, 'compact categories contain actual native Krita tag URL', tag=native_tag_url)
                library_pin = lib.findChild(QToolButton, 'skrita_pin_library_category')
                check(library_pin is not None and library_pin.isEnabled(), 'native library tag exposes Pin category to Palette')
                click(library_pin)
                check(not lib.isVisible() and categories.currentData() == native_tag_url and pin.isChecked(),
                      'library Pin displays complete actual category in palette')
                click(pin)
                check(strip.property('brushSetCount') == native_tag_count and preset() == original,
                      'compact category browses native tagged resources without applying brush')
                check(all(b.accessibleName() in native_tag_names for b in visible_tiles()),
                      'category thumbnails belong to actual native tag')
                category_tile = next((b for b in visible_tiles() if b.accessibleName() != original[0]), None)
                check(category_tile is not None, 'actual category exposes a different installed brush to select')
                category_name = category_tile.accessibleName()
                click(category_tile)
                check(preset()[0] == category_name and indicator.property('currentBrushName') == category_name
                      and saved_favourites() == initial,
                      'category tile selects actual native preset without changing favourites')
                before = len(activations)
                click(category_tile)
                properties_open(before)
                original = preset()
                check(pin.isEnabled() and not pin.isChecked(), 'real tag category can be pinned')
                click(pin)
                check(pin.isChecked() and native_tag_url in QSettings().value('skrita/brushes/pinnedTagsV1')
                      and categories.currentIndex() == 1 and saved_favourites() == initial,
                      'pinning stores stable tag URL beside favourites without changing favourite resources')
                click(pin)
                check(not pin.isChecked() and native_tag_url not in (QSettings().value('skrita/brushes/pinnedTagsV1') or []),
                      'unpinning preserves native tag resources')
                click(pin)
                pinned_tag_url = native_tag_url
                categories.setCurrentIndex(categories.findData('All'))
                pump()
                check(strip.property('brushSetCount') == count and not previous.isEnabled() and following.isEnabled(),
                      'All set has real installed count and enabled next page')
                first_page = [b.accessibleName() for b in visible_tiles()]
                click(following)
                check(previous.isEnabled() and strip.property('brushPage') == 1
                      and [b.accessibleName() for b in visible_tiles()] != first_page and preset() == original,
                      'down arrow displays the next brush page without applying a brush')
                click(previous)
                check(not previous.isEnabled() and strip.property('brushPage') == 0
                      and [b.accessibleName() for b in visible_tiles()] == first_page,
                      'up arrow restores first page and visibly disables at limit')
                # Both limits are checked against the entire real installed library.
                for _ in range(count):
                    if not following.isEnabled():
                        break
                    click(following)
                last_page = strip.property('brushPage')
                check(not following.isEnabled() and last_page > 0 and previous.isEnabled(),
                      'last brush page visibly disables the down arrow', page=last_page)
                old_size, old_capacity = strip.size(), strip.property('brushPageCapacity')
                resize_by(QPoint(100, 80), cancel=True)
                resize_by(QPoint(100, 80))
                check(strip.width() > old_size.width() and strip.height() > old_size.height()
                      and strip.property('brushPageCapacity') > old_capacity
                      and strip.parentWidget().rect().contains(strip.geometry()),
                      'corner drag expands bounded palette and exposes more brushes')
                grip.setFocus()
                old_width = strip.width()
                QTest.keyClick(grip, Qt.Key_Right, Qt.ShiftModifier)
                pump()
                check(strip.width() > old_width, 'keyboard can resize visible palette corner')
                categories.setCurrentIndex(0)
                pump()
                check(not pin.isEnabled() and not previous.isEnabled() and not following.isEnabled(),
                      'favourites remain independent and both page limits disable when all fit')
                click(opener)
                combo.setCurrentIndex(0)
                search.setText('zzzz_no_brush_matches')
                pump()
                check(model.rowCount() == 0 and lib.isVisible() and preset() == original,
                      'no-match search preserves actual canvas preset')
                search.clear()
                pump()
                check(model.rowCount() == count, 'clearing search restores installed resources')
                storage = next(b for b in chooser.findChildren(QToolButton)
                               if b.metaObject().className() == 'KisStorageChooserWidget')
                click(storage)
                popup = QApplication.activePopupWidget()
                check(popup is not None and lib.isVisible(), 'native storage popup opens without hiding library')
                QTest.keyClick(popup, Qt.Key_Escape)
                pump()
                check(lib.isVisible() and QApplication.activePopupWidget() is None,
                      'storage popup dismissal preserves library')
                favourite_names = {b.toolTip().split('\n')[1] for b in tiles() if '\n' in b.toolTip()}
                # Only choose a unique installed name: public PyKrita has no database-ID getter.
                resources = app.resources('preset')
                names = [model.index(i, 0).data(Qt.UserRole + 2) for i in range(model.rowCount())]
                idx = next(model.index(i, 0) for i, name in enumerate(names)
                           if name not in favourite_names and name != original[0]
                           and names.count(name) == 1 and name in resources)
                target_name = idx.data(Qt.UserRole + 2)
                target = (target_name, resources[target_name].filename())
                target_id = idx.data(Qt.UserRole)
                grid.scrollTo(idx)
                pump()
                point = grid.visualRect(idx).center()
                QTest.mousePress(grid.viewport(), Qt.LeftButton, Qt.NoModifier, point)
                pump()
                check(preset() == original, 'grid press does not apply preset')
                QTest.mouseRelease(grid.viewport(), Qt.LeftButton, Qt.NoModifier, QPoint(grid.viewport().width() + 50, grid.viewport().height() // 2))
                pump()
                check(preset() == original, 'release outside cancels selection')
                grid.scrollTo(idx)
                pump()
                point = grid.visualRect(idx).center()
                click(grid.viewport(), point)
                check(preset() == target, 'single grid click applies actual installed name and filename')
                check(grid.currentIndex().data(Qt.UserRole) == target_id, 'native selected row matches chosen resource')
                check(len(tiles()) == 8 and saved_favourites() == initial,
                      'quick selection leaves favourites and persistence unchanged')
                check(any(target_name in l.text() for l in lib.findChildren(QLabel)),
                      'library current-brush label follows actual selection')
                check(indicator.property('currentBrushName') == target_name and not indicator.icon().isNull()
                      and target_name in strip.findChild(QLabel, 'skrita_palette_current_name').text(),
                      'current-brush name and preview follow a resource outside favourites')
                toolbar = w.findChild(QToolBar, 'skrita_compact_toolbar')
                click(toolbar.widgetForAction(toggle))
                check(not strip.isVisible() and not lib.isVisible() and not toggle.isChecked()
                      and indicator.isVisible() and indicator.property('currentBrushName') == target_name,
                      'current brush stays visible in toolbar while palette and library are hidden')
                before = len(activations)
                click(indicator)
                properties_open(before)
                show_favourites()
                click(opener)
                QTest.keyClick(grid, Qt.Key_Down)
                pump()
                keyboard_name = grid.currentIndex().data(Qt.UserRole + 2)
                check(preset() == target, 'keyboard navigation browses without applying')
                QTest.keyClick(grid, Qt.Key_Return)
                pump()
                check(preset()[0] == keyboard_name, 'Enter applies highlighted installed preset')
                grid.scrollTo(idx)
                pump()
                point = grid.visualRect(idx).center()
                click(grid.viewport(), point)
                check(preset() == target, 'target restored before pinning')
                counter = OrderCounter()
                QApplication.instance().installEventFilter(counter)
                try:
                    for sibling in lib.parentWidget().findChildren(QWidget, options=Qt.FindDirectChildrenOnly):
                        if sibling != lib and sibling.objectName().startswith('skrita_overlay_') and sibling.isVisible():
                            sibling.raise_()
                    pump()
                    settled = counter.count
                    QTest.qWait(200)
                    pump()
                    hit = QApplication.widgetAt(search.mapToGlobal(search.rect().center()))
                    check((hit is search or search.isAncestorOf(hit)) and counter.count == settled and settled < 30,
                          'library stays interactive after real sibling raises and z-order converges', raises=settled)
                finally:
                    QApplication.instance().removeEventFilter(counter)
                before = len(activations)
                click(grid.viewport(), point)
                properties_open(before, close=False)
                counter = OrderCounter()
                QApplication.instance().installEventFilter(counter)
                try:
                    click(opener)
                    settled = counter.count
                    QTest.qWait(200)
                    pump()
                    hit = QApplication.widgetAt(grid.viewport().mapToGlobal(grid.viewport().rect().center()))
                    check(panel.isVisible() and lib.isVisible() and hit == grid.viewport()
                          and counter.count == settled and settled < 30,
                          'real Properties and library coexist with stable interactive stacking', raises=settled)
                finally:
                    QApplication.instance().removeEventFilter(counter)
                QTest.keyClick(grid, Qt.Key_Escape)
                pump()
                check(not lib.isVisible() and panel.isVisible(), 'Escape closes library without closing real Properties')
                click(close_prop)
                click(opener)
                click(add)
                check(len(tiles()) == 9 and lib.isVisible(), 'explicit Add pins current brush and keeps library open')
                saved = saved_favourites()
                check(len(saved) == 9 and all(k in saved[-1] for k in ('md5', 'filename', 'resource_name', 'paintop_id'))
                      and 'resourceId' not in saved[-1], 'favourites store portable resource identity')
                check(saved[-1]['resource_name'] == target[0] and saved[-1]['filename'] == target[1],
                      'persisted identity matches selected preset')
                (OUT / 'expected.json').write_text(json.dumps({'identity': saved[-1], 'favourites': saved}))
                click(add)
                check(len(tiles()) == 9, 'duplicate Add does not duplicate favourite')
                library_prop = next(b for b in lib.findChildren(QToolButton) if b.accessibleName() == 'Brush Properties')
                before = len(activations)
                click(library_prop)
                properties_open(before)
                before = len(activations)
                QTest.mousePress(prop, Qt.LeftButton, Qt.NoModifier, prop.rect().center())
                pump()
                check(len(activations) == before, 'Properties press alone does not activate')
                QTest.keyClick(prop, Qt.Key_Escape)
                QTest.mouseRelease(prop, Qt.LeftButton, Qt.NoModifier, prop.rect().center())
                pump()
                check(len(activations) == before and QWidget.mouseGrabber() is None,
                      'Escape cancels Properties press and releases capture')
                click(prop)
                properties_open(before)
                selected = next(b for b in tiles() if b.isChecked())
                before = len(activations)
                reveal_favourite(selected)
                click(selected)
                properties_open(before)
                click(opener)
                grid.scrollTo(idx)
                pump()
                point = grid.visualRect(idx).center()
                before = len(activations)
                QTest.mouseDClick(grid.viewport(), Qt.LeftButton, Qt.NoModifier, point)
                QTest.mouseRelease(grid.viewport(), Qt.LeftButton, Qt.NoModifier, point)
                pump()
                properties_open(before)
                click(opener)
                QTest.keyClick(grid, Qt.Key_Escape)
                pump()
                check(not lib.isVisible() and not opener.isChecked(), 'Escape closes library and clears header state')
                w.resize(800, 600)
                pump()
                reset.trigger()
                pump()
                show_favourites()
                click(opener)
                check(w.size().width() == 800 and w.size().height() == 600, 'test uses real 800x600 main window')
                check(lib.isVisible() and lib.parentWidget().rect().contains(lib.geometry()),
                      'library fits small viewport', library=lib.geometry().getRect(), parent=lib.parentWidget().rect().getRect())
                w.grab().save(str(OUT / 'library-800x600.png'))
                before = len(activations)
                click(library_prop)
                properties_open(before)
                w.resize(1440, 900)
                pump()
                click(opener)
                w.grab().save(str(OUT / 'library-1440x900.png'))
                QTest.keyClick(grid, Qt.Key_Escape)
                pump()
                resize_by(QPoint(80, 60))
                expected = json.loads((OUT / 'expected.json').read_text())
                expected.update(pinned_tag_url=pinned_tag_url, palette_geometry=strip.geometry().getRect())
                (OUT / 'expected.json').write_text(json.dumps(expected))
            else:
                expected = json.loads((OUT / 'expected.json').read_text())
                identity = expected['identity']
                saved = saved_favourites()
                if PHASE == 'restart':
                    check(strip.geometry().getRect() == tuple(expected['palette_geometry']),
                          'fresh process restores resized palette geometry', geometry=strip.geometry().getRect())
                    restored = categories.findData(expected['pinned_tag_url'])
                    check(restored == 1 and categories.itemText(restored).startswith('★'),
                          'fresh process restores actual pinned category beside favourites')
                    check(saved == expected['favourites'] and len(tiles()) == 9,
                          'fresh process restores all nine portable favourite identities')
                    tile = tiles()[-1]
                    check(tile.text() != '?' and not tile.icon().isNull(), 'restored favourite resolves installed thumbnail')
                    reveal_favourite(tile)
                    click(tile)
                    check(preset() == (identity['resource_name'], identity['filename']),
                          'restored favourite applies same actual installed preset')
                    before = len(activations)
                    click(prop)
                    properties_open(before)
                    remove = next(b for b in strip.findChildren(QToolButton) if b.accessibleName() == 'Remove brush')
                    click(remove)
                    check(len(tiles()) == 8 and len(saved_favourites()) == 8,
                          'removing restored favourite persists list immediately')
                else:
                    check(len(tiles()) == 8 and len(saved) == 8 and identity not in saved,
                          'second restart preserves favourite removal')
                click(opener)
                check(any(model.index(i, 0).data(Qt.UserRole + 2) == identity['resource_name']
                          for i in range(model.rowCount())), 'removed favourite remains an installed library resource')
            check(w.menuBar().isHidden() and not any(d.isVisible() for d in w.findChildren(QDockWidget))
                  and w.findChild(QToolBar, 'skrita_compact_toolbar').isVisible(),
                  'library and Properties preserve simplified workspace')
            check(pixels(doc) == baseline and not doc.modified(), 'brush UI preserves artwork and clean state')
            other = app.createDocument(32, 32, 'Disposable context switch', 'RGBA', 'U8',
                                       'sRGB-elle-V2-srgbtrc.icc', 72)
            other.setBatchmode(True)
            other_ink = other.createNode('Disposable second ink', 'paintlayer')
            other.rootNode().addChildNode(other_ink, None)
            other.setActiveNode(other_ink)
            win.addView(other)
            app.setActiveDocument(other)
            pump()
            check(not lib.isVisible() and not opener.isChecked(), 'document switch closes library and header state')
            other.setModified(False)
            other.close()
            pump()
            click(opener)
            check(lib.isVisible(), 'library reopens after document switch')
            doc.setModified(False)
            doc.close()
            pump()
            check(not lib.isVisible() and QWidget.mouseGrabber() is None, 'document close hides library and releases capture')
            check(not app.documents(), 'private documents close cleanly')
            report['passed'] = True
        except Exception:
            report['error'] = traceback.format_exc()
            print(report['error'], flush=True)
            w.grab().save(str(OUT / (PHASE + '-failure.png')))
        finally:
            (OUT / (PHASE + '.json')).write_text(json.dumps(report, indent=2))
            for doc in list(app.documents()):
                doc.setModified(False)
                doc.close()
                pump()
            QTimer.singleShot(100, w.close)


Krita.instance().addExtension(Probe(Krita.instance()))
