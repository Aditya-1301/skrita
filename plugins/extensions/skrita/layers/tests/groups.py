# SPDX-License-Identifier: GPL-2.0-or-later
"""Production-build group regression probe; call run() in a PyKrita callback.

No test exports, native addresses, build, launcher, nested qWait/processEvents,
profile writes, or application exit. All operations use one disposable document.
Each continuation returns to Krita's outer event loop before checking the model.
"""
import hashlib
import json
import traceback
from pathlib import Path

from krita import Krita
from PyQt5.QtCore import Qt, QPoint, QPointF, QModelIndex, QTimer, QEvent
from PyQt5.QtGui import (QContextMenuEvent, QDrag, QDragEnterEvent,
                         QDragMoveEvent, QDropEvent, QMouseEvent)
from PyQt5.QtTest import QTest
from PyQt5.QtWidgets import (QApplication, QWidget, QTreeView, QToolButton,
                             QPushButton, QMenu, QMessageBox, QStackedWidget)

_runs = []


def run(output='/tmp/skrita-groups-probe', finished=None):
    """Return immediately; write result.json asynchronously and call finished(result).

    Use a disposable PyKrita callback in an isolated application/profile. The
    production plugin must already be installed. The caller owns app teardown.
    """
    probe = _Probe(Path(output), finished)
    _runs.append(probe)
    QTimer.singleShot(0, probe.start)
    return probe


class _Probe:
    def __init__(self, output, finished):
        self.output, self.finished = output, finished
        self.checks, self.doc = [], None
        self.original_doc, self.original_workspace = None, None
        self.steps, self.attempts = None, 0
        self.error, self.layers_were_visible = None, None

    def check(self, value, name):
        self.checks.append({'name': name, 'passed': bool(value)})
        print(('PASS ' if value else 'FAIL ') + name, flush=True)
        if not value:
            raise AssertionError(name)

    def start(self):
        try:
            self.output.mkdir(parents=True, exist_ok=True)
            self.app = Krita.instance()
            self.window = self.app.activeWindow()
            if not self.window:
                raise RuntimeError('Open a disposable application window before run().')
            self.main = self.window.qwindow()
            self.original_doc = self.app.activeDocument()
            toggle = self.app.action('skrita_toggle_workspace')
            self.original_workspace = toggle.isChecked() if toggle else None
            if toggle and not toggle.isChecked():
                toggle.trigger()
            self.doc = self.app.createDocument(64, 64, 'Disposable group probe',
                'RGBA', 'U8', 'sRGB-elle-V2-srgbtrc.icc', 72)
            self.a = self.doc.createNode('Probe A', 'paintlayer')
            self.b = self.doc.createNode('Probe B', 'paintlayer')
            self.outside = self.doc.createNode('Probe Outside', 'paintlayer')
            self.destination = self.doc.createGroupLayer('Probe Destination')
            for node in (self.a, self.b, self.outside, self.destination):
                self.doc.rootNode().addChildNode(node, None)
            for value, node in enumerate((self.a, self.b, self.outside), 1):
                node.setPixelData(bytes([value * 40, 70, 120, 255]) * 64, 0, 0, 8, 8)
            self.hashes = [self.digest(n) for n in (self.a, self.b, self.outside)]
            self.doc.refreshProjection()
            self.window.addView(self.doc)
            self.app.setActiveDocument(self.doc)
            # Do not use Document.activeNode/setActiveNode to force readiness.
            QTimer.singleShot(100, self.ready)
        except BaseException:
            self.fail()

    def ready(self):
        try:
            self.palette = self.main.findChild(QWidget, 'skrita_overlay_layers')
            self.tree = self.palette.findChild(QTreeView, 'skrita_layer_tree') if self.palette else None
            if not self.tree or self.find('Probe B') is None:
                self.attempts += 1
                if self.attempts >= 100:
                    raise AssertionError('Production layer model did not bind within 10 seconds.')
                QTimer.singleShot(100, self.ready)
                return
            self.layers_were_visible = self.palette.isVisible()
            if not self.layers_were_visible:
                self.app.action('skrita_toggle_layers').trigger()
            self.palette.findChild(QStackedWidget, 'skrita_layer_pages').setCurrentIndex(0)
            self.palette.raise_()
            self.more = next(b for b in self.palette.findChildren(QToolButton)
                             if b.accessibleName() == 'Layer actions')
            self.menu = self.more.menu()
            self.trash = self.palette.findChild(QToolButton, 'skrita_delete_layer')
            self.steps = self.scenario()
            self.advance()
        except BaseException:
            self.fail()

    def advance(self):
        try:
            delay = next(self.steps)
            QTimer.singleShot(delay, self.advance)
        except StopIteration:
            self.finish()
        except BaseException:
            self.fail()

    def find(self, name, parent=QModelIndex()):
        model = self.tree.model()
        for row in range(model.rowCount(parent)):
            index = model.index(row, 0, parent)
            if index.data() == name:
                return index
            child = self.find(name, index)
            if child is not None:
                return child
        return None

    def index(self, node):
        index = self.find(node.name())
        self.check(index is not None, 'native row exists: ' + node.name())
        self.tree.scrollTo(index)
        return index

    def select(self, node, modifiers=Qt.NoModifier):
        rect = self.tree.visualRect(self.index(node))
        QTest.mouseClick(self.tree.viewport(), Qt.LeftButton, modifiers,
                         QPoint(rect.left() + 61, rect.top() + 14))

    def action(self, text):
        self.menu.aboutToShow.emit()
        action = next(a for a in self.menu.actions() if a.text() == text)
        self.check(action.isEnabled(), 'enabled action: ' + text)
        action.trigger()

    def undo(self):
        self.app.action('edit_undo').trigger()

    def redo(self):
        self.app.action('edit_redo').trigger()

    def await_state(self, predicate):
        # Node and tree signals can arrive in different event-loop turns.
        for _ in range(50):
            yield 100
            if predicate():
                return
        raise AssertionError('Timed out waiting for document and layer tree to synchronize')

    def children(self, node=None):
        return [str(n.uniqueId()) for n in (node or self.doc.rootNode()).childNodes()]

    @staticmethod
    def uid(node):
        return str(node.uniqueId()) if node else None

    @staticmethod
    def digest(node):
        return hashlib.sha256(bytes(node.pixelData(0, 0, 8, 8))).hexdigest()

    def artwork(self, label):
        self.check([self.digest(n) for n in (self.a, self.b, self.outside)] == self.hashes,
                   label + ' preserves every source pixel')

    def context(self, node, operation):
        errors = []
        def choose():
            menu = QApplication.activePopupWidget()
            try:
                self.check(isinstance(menu, QMenu) and menu.objectName() == 'skrita_layer_context_menu',
                           'real context menu targets clicked row')
                operation(menu)
            except BaseException:
                errors.append(traceback.format_exc())
            finally:
                if isinstance(menu, QMenu):
                    menu.close()
        rect = self.tree.visualRect(self.index(node))
        point = QPoint(rect.left() + 61, rect.top() + 14)
        QTimer.singleShot(60, choose)
        QApplication.sendEvent(self.tree.viewport(), QContextMenuEvent(
            QContextMenuEvent.Mouse, point, self.tree.viewport().mapToGlobal(point)))
        if errors:
            raise AssertionError(errors[0])

    def into(self, menu, destination):
        submenu = menu.findChild(QMenu, 'skrita_move_into_group')
        self.check(submenu is not None, 'context supplies move-into alternative')
        submenu.aboutToShow.emit()
        action = next(a for a in submenu.actions() if a.text() == destination.name())
        self.check(action.isEnabled(), 'destination folder is eligible')
        action.trigger()

    def out(self, menu):
        action = next(a for a in menu.actions() if a.objectName() == 'skrita_move_out_of_group')
        self.check(action.isEnabled(), 'context supplies move-out alternative')
        action.trigger()

    def drag(self, source, target, above=False):
        """Send native drag events under a real QDrag with the production source.

        This exercises the view's DropEnabled initialization, collapsed-folder
        handling, target validation, and native model/undo path. OS pointer and
        tablet drag delivery remain manual gates.
        """
        self.select(source)
        source_index = self.index(source)
        rect = self.tree.visualRect(source_index)
        self.check(self.tree.dragEnabled() and self.tree.selectionModel().isSelected(source_index)
                   and self.tree.viewport().rect().contains(rect.topRight() + QPoint(-12,20)),
                   'visible source row is selected and draggable')
        QTest.mousePress(self.tree.viewport(), Qt.LeftButton,
                         pos=QPoint(rect.right() - 12, rect.top() + 20))
        errors, delivered = [], []
        def deliver():
            try:
                drags = self.tree.findChildren(QDrag)
                self.check(bool(drags), 'dotted handle starts the production native Qt drag')
                drag = drags[-1]
                target_index = self.index(target)
                rect = self.tree.visualRect(target_index)
                point = QPoint(rect.left() + 65, rect.top() + (1 if above else 24))
                enter = QDragEnterEvent(point, Qt.MoveAction, drag.mimeData(), Qt.LeftButton, Qt.NoModifier)
                QApplication.sendEvent(self.tree.viewport(), enter)
                self.check(enter.source() == self.tree and enter.isAccepted(), 'production tree accepts internal drag')
                if not above:
                    self.check(bool(self.tree.model().flags(target_index) & Qt.ItemIsDropEnabled),
                               'drag-enter enables native folder drop flag')
                move = QDragMoveEvent(point, Qt.MoveAction, drag.mimeData(), Qt.LeftButton, Qt.NoModifier)
                QApplication.sendEvent(self.tree.viewport(), move)
                self.check(move.isAccepted(), 'native drag position is accepted')
                drop = QDropEvent(QPointF(point), Qt.MoveAction, drag.mimeData(), Qt.LeftButton, Qt.NoModifier)
                drop.setDropAction(Qt.MoveAction)
                QApplication.sendEvent(self.tree.viewport(), drop)
                self.check(drop.isAccepted(), 'production tree accepts native move drop')
                delivered.append(True)
            except BaseException:
                errors.append(traceback.format_exc())
            finally:
                QDrag.cancel()
                QTest.mouseRelease(self.tree.viewport(), Qt.LeftButton)
        timer = QTimer()
        timer.setSingleShot(True)
        timer.timeout.connect(deliver)
        timer.start(80)
        # The held-button event crosses Qt's drag threshold and invokes the
        # actual C++ LayerTree::startDrag override; delivery runs in QDrag::exec.
        for displacement in (2, 16, 32):
            point = QPoint(rect.right() - 12 - displacement, rect.top() + 20)
            QApplication.sendEvent(self.tree.viewport(), QMouseEvent(
                QEvent.MouseMove, QPointF(point), QPointF(self.tree.viewport().mapToGlobal(point)),
                Qt.NoButton, Qt.LeftButton, Qt.NoModifier))
            if delivered or errors:
                break
        timer.stop()
        if not delivered:
            QTest.mouseRelease(self.tree.viewport(), Qt.LeftButton)
        if errors:
            raise AssertionError(errors[0])
        self.check(bool(delivered), 'drag event sequence ran within real Qt drag')

    def delete_group(self, confirm):
        errors = []
        def choose():
            dialog = QApplication.activeModalWidget()
            try:
                self.check(isinstance(dialog, QMessageBox) and dialog.objectName() == 'skrita_delete_group_confirmation',
                           'populated group deletion requires explicit confirmation')
                self.check(dialog.defaultButton() == dialog.button(QMessageBox.Cancel),
                           'Cancel is the default destructive-dialog button')
                button = (next(b for b in dialog.buttons() if dialog.buttonRole(b) == QMessageBox.DestructiveRole)
                          if confirm else dialog.button(QMessageBox.Cancel))
                QTest.mouseClick(button, Qt.LeftButton)
            except BaseException:
                errors.append(traceback.format_exc())
                if isinstance(dialog, QMessageBox):
                    dialog.reject()
        QTimer.singleShot(60, choose)
        QTest.mouseClick(self.trash, Qt.LeftButton)
        if errors:
            raise AssertionError(errors[0])

    def scenario(self):
        root = self.doc.rootNode()
        self.check(self.tree.selectionMode() == QTreeView.ExtendedSelection, 'desktop Shift multi-selection is enabled')
        self.select(self.outside)
        yield 180
        before = self.children()
        QTest.mouseClick(self.palette.findChild(QPushButton, 'skrita_new_group'), Qt.LeftButton)
        yield 250
        created = [n for n in root.childNodes() if self.uid(n) not in before]
        self.check(len(created) == 1 and created[0].type() == 'grouplayer' and not created[0].childNodes(),
                   'header creates an actual empty native group')
        self.check(created[0].passThroughMode(), 'new group defaults to Pass Through')
        self.undo()
        yield 200
        self.check(self.children() == before, 'one Undo removes the new group')
        self.redo()
        yield 200
        self.check(self.uid(created[0]) in self.children(), 'Redo restores same native group')
        self.undo()
        yield 200
        self.select(self.b)
        self.select(self.a, Qt.ShiftModifier)
        yield 180
        self.check(len(self.tree.selectionModel().selectedRows()) == 2, 'Shift selects both sibling layers')
        original = self.children()
        self.action('Group selected layers')
        yield 250
        self.group = self.a.parentNode()
        self.check(self.group.type() == 'grouplayer' and self.uid(self.b.parentNode()) == self.uid(self.group),
                   'grouping reparents both native layers')
        self.check(self.children(self.group) == [self.uid(self.a), self.uid(self.b)], 'grouping preserves stacking order')
        self.check(self.group.passThroughMode(), 'selected-layer group defaults to Pass Through')
        self.undo()
        yield 200
        self.check(self.children() == original, 'one Undo restores both layers and exact sibling order')
        self.check(len(self.tree.selectionModel().selectedRows()) == 2, 'group Undo restores native multi-selection')
        self.redo()
        yield 200
        self.check(self.children(self.group) == [self.uid(self.a), self.uid(self.b)], 'grouping Redo preserves native identities')
        self.artwork('group/undo/redo')
        index = self.index(self.group)
        self.tree.setExpanded(index, True)
        rect = self.tree.visualRect(index)
        QTest.mouseClick(self.tree.viewport(), Qt.LeftButton, pos=QPoint(rect.left()+22, rect.top()+24))
        yield 100
        self.check(not self.tree.isExpanded(index), 'visible folder fold control collapses group')
        self.check(self.group.visible() and self.a.visible() and self.b.visible(), 'folding leaves artwork visibility unchanged')
        self.palette.grab().save(str(self.output / 'folded-group.png'))
        QTest.mouseClick(self.tree.viewport(), Qt.LeftButton, pos=QPoint(rect.left()+22, rect.top()+24))
        yield 100
        self.check(self.tree.isExpanded(index), 'same folder control expands group')
        self.select(self.group)
        QTest.keyClick(self.tree, Qt.Key_Space)
        self.check(not self.tree.isExpanded(index), 'Space folds selected folder for keyboard use')
        QTest.keyClick(self.tree, Qt.Key_Space)
        yield 100
        rect = self.tree.visualRect(self.index(self.group))
        QTest.mouseClick(self.tree.viewport(), Qt.LeftButton, pos=QPoint(rect.right()-134, rect.bottom()-15))
        yield 180
        self.check(not self.group.visible() and self.a.visible() and self.b.visible(), 'folder eye hides container without rewriting child visibility')
        self.undo()
        yield 180
        self.check(self.group.visible(), 'group visibility is undoable')
        self.select(self.outside)
        yield 100
        self.context(self.outside, lambda menu: self.into(menu, self.destination))
        yield 1300
        self.check(self.uid(self.outside.parentNode()) == self.uid(self.destination), 'context move reparents native layer into folder')
        self.context(self.outside, self.out)
        yield 1300
        self.check(self.uid(self.outside.parentNode()) == self.uid(root) and self.uid(self.destination) in self.children(),
                   'move-out keeps an empty source folder')
        self.undo()
        yield 200
        self.check(self.uid(self.outside.parentNode()) == self.uid(self.destination), 'move-out Undo restores parent')
        self.undo()
        yield 200
        self.check(self.uid(self.outside.parentNode()) == self.uid(root), 'move-into Undo restores original parent')
        self.tree.setExpanded(self.index(self.destination), False)
        self.drag(self.outside, self.destination)
        yield 1300
        self.check(self.uid(self.outside.parentNode()) == self.uid(self.destination), 'drop onto folded folder moves layer inside')
        self.check(self.tree.isExpanded(self.index(self.destination)), 'folder drop opens destination')
        self.drag(self.outside, self.group, above=True)
        yield 1300
        self.check(self.uid(self.outside.parentNode()) == self.uid(root), 'drop at root boundary moves layer out of folder')
        self.undo()
        yield 200
        self.check(self.uid(self.outside.parentNode()) == self.uid(self.destination), 'drag-out native Undo restores parent')
        self.undo()
        yield 200
        self.check(self.uid(self.outside.parentNode()) == self.uid(root), 'drag-in native Undo restores parent')
        self.artwork('move and drag')
        self.select(self.group)
        yield 100
        submenu = self.menu.findChild(QMenu, 'skrita_move_into_group')
        submenu.aboutToShow.emit()
        self.check(not next(a for a in submenu.actions() if a.text() == self.group.name()).isEnabled(),
                   'moving a folder into itself is disabled')
        self.destination.setLocked(True)
        submenu.aboutToShow.emit()
        self.check(not next(a for a in submenu.actions() if a.text() == self.destination.name()).isEnabled(),
                   'moving into a locked destination is disabled')
        self.destination.setLocked(False)
        self.menu.aboutToShow.emit()
        label_menu = self.menu.findChild(QMenu, 'skrita_layer_color_labels')
        label_menu.aboutToShow.emit()
        next(a for a in label_menu.actions() if a.objectName() == 'skrita_layer_color_label_6').trigger()
        yield 200
        self.check(all(n.colorLabel() == 6 for n in (self.group, self.a, self.b)), 'desktop group colour label propagates to child layers')
        self.undo()
        yield 180
        self.check(all(n.colorLabel() == 0 for n in (self.group, self.a, self.b)), 'one Undo restores group and child labels')
        self.action('Pass Through')
        yield 180
        self.check(not self.group.passThroughMode(), 'group can use isolated Normal compositing')
        self.undo()
        yield 180
        self.check(self.group.passThroughMode(), 'Pass Through change is undoable')
        self.action('Ungroup')
        yield 250
        self.check(self.uid(self.group) not in self.children() and self.uid(self.a.parentNode()) == self.uid(root)
                   and self.uid(self.b.parentNode()) == self.uid(root), 'Ungroup removes only folder and retains all children')
        self.artwork('Ungroup')
        self.check(self.tree.currentIndex().data() in (self.a.name(), self.b.name()), 'Ungroup selects a surviving child row')
        self.undo()
        yield from self.await_state(lambda: self.app.action('edit_redo').isEnabled()
                                    and self.find(self.group.name()) is not None
                                    and self.children(self.group) == [self.uid(self.a), self.uid(self.b)])
        self.check(self.children(self.group) == [self.uid(self.a), self.uid(self.b)], 'Ungroup Undo restores original folder and children')
        self.redo()
        yield from self.await_state(lambda: self.find(self.group.name()) is None
                                    and self.uid(self.a.parentNode()) == self.uid(root)
                                    and self.uid(self.b.parentNode()) == self.uid(root))
        self.check(self.uid(self.a.parentNode()) == self.uid(root), 'Ungroup Redo retains artwork')
        self.undo()
        yield from self.await_state(lambda: self.find(self.group.name()) is not None)
        self.check(self.uid(self.group) in self.children(), 'second Undo restores group to the document')
        self.select(self.group)
        yield 100
        self.delete_group(False)
        yield 150
        self.check(self.uid(self.group) in self.children() and len(self.group.childNodes()) == 2, 'Cancel protects populated group and descendants')
        self.delete_group(True)
        yield 2500
        self.check(self.uid(self.group) not in self.children(), 'explicit confirmation deletes group and contents')
        self.undo()
        yield 200
        self.check(self.children(self.group) == [self.uid(self.a), self.uid(self.b)], 'native delete Undo restores group and both layers')
        self.artwork('delete Undo')
        self.palette.grab().save(str(self.output / 'expanded-group.png'))

    def fail(self):
        self.error = traceback.format_exc()
        print(self.error, flush=True)
        self.finish()

    def finish(self):
        # Teardown gets its own outer callback; never close another document or app.
        QTimer.singleShot(0, self.cleanup)

    def cleanup(self):
        try:
            if self.layers_were_visible is False and self.palette.isVisible():
                self.app.action('skrita_toggle_layers').trigger()
            if self.doc:
                self.doc.setModified(False)
                self.doc.close()
            if self.original_doc:
                self.app.setActiveDocument(self.original_doc)
            toggle = self.app.action('skrita_toggle_workspace')
            if toggle and self.original_workspace is False and toggle.isChecked():
                toggle.trigger()
        except BaseException:
            self.error = (self.error or '') + '\nCleanup: ' + traceback.format_exc()
        result = {'status': 'failed' if self.error else 'passed', 'checks': self.checks}
        if self.error:
            result['error'] = self.error
        self.output.mkdir(parents=True, exist_ok=True)
        (self.output / 'result.json').write_text(json.dumps(result, indent=2))
        print('GROUP PROBE ' + result['status'] + ': ' + str(self.output / 'result.json'), flush=True)
        if self in _runs:
            _runs.remove(self)
        if self.finished:
            self.finished(result)
