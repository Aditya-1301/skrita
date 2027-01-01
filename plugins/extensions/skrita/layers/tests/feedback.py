# SPDX-License-Identifier: GPL-2.0-or-later
"""Layer-editor feedback regressions, called by the disposable runtime fixture.

These drive the delegate's real pointer hit areas and the real context menu;
assertions inspect native node state and Undo, never a replacement model.
"""
import sys
from PyQt5 import sip
from PyQt5.QtCore import Qt, QPoint, QTimer
from PyQt5.QtGui import QContextMenuEvent
from PyQt5.QtWidgets import QApplication, QTreeView, QPushButton, QToolButton, QSpinBox, QMenu, QStackedWidget, QAction
from PyQt5.QtTest import QTest


def run(app, doc, palette, base, ink, check, wait):
    pages = palette.findChild(QStackedWidget, 'skrita_layer_pages')
    pages.setCurrentIndex(0)
    tree = palette.findChild(QTreeView, 'skrita_layer_tree')
    remove = palette.findChild(QToolButton, 'skrita_delete_layer')
    group = palette.findChild(QPushButton, 'skrita_new_group')
    more = next(b for b in palette.findChildren(QToolButton)
                if b.accessibleName() == 'Layer actions')
    model_address = sip.unwrapinstance(tree.model())

    def undo():
        app.action('edit_undo').trigger()
        wait()
        doc.waitForDone()

    def find(name, parent=None):
        model = tree.model()
        if parent is None:
            from PyQt5.QtCore import QModelIndex
            parent = QModelIndex()
        for row in range(model.rowCount(parent)):
            index = model.index(row, 0, parent)
            if index.data() == name:
                return index
            child = find(name, index)
            if child is not None:
                return child
        return None

    def row_control(node, control):
        index = find(node.name())
        check(index is not None, 'feedback row is present: ' + node.name())
        tree.scrollTo(index)
        wait()
        rect = tree.visualRect(index)
        point = QPoint(rect.right() - 150 + control * 30 + 16,
                       rect.bottom() - 15)
        check(tree.viewport().rect().contains(point), 'row control is visible')
        return point

    def popup(operation, trigger):
        errors = []
        def act():
            menu = QApplication.activePopupWidget()
            try:
                check(isinstance(menu, QMenu), 'real layer popup opened')
                operation(menu)
            except BaseException:
                errors.append(sys.exc_info())
            finally:
                if isinstance(menu, QMenu):
                    menu.close()
        QTimer.singleShot(120, act)
        trigger()
        if errors:
            kind, error, tb = errors[0]
            raise error.with_traceback(tb)
        wait()
        doc.waitForDone()

    doc.setActiveNode(ink)
    wait()
    check(group.isVisible() and group.text() == 'New group',
          'new group is a labelled control on the regular page')
    count = len(doc.rootNode().childNodes())
    QTest.mouseClick(group, Qt.LeftButton)
    wait()
    doc.waitForDone()
    check(len(doc.rootNode().childNodes()) == count + 1,
          'regular-page group control creates native empty group')
    undo()
    check(len(doc.rootNode().childNodes()) == count, 'regular-page new group undo')
    doc.setActiveNode(ink)
    wait()

    # A hidden docker can disable its action even with an editable native node.
    # The compact editor must still delete the displayed node through the manager.
    docker_remove = app.action('remove_layer')
    if docker_remove:
        docker_remove.setEnabled(False)
    check(remove.isEnabled(), 'trash uses native-node eligibility independently of docker action')
    count = len(doc.rootNode().childNodes())
    QTest.mouseClick(remove, Qt.LeftButton)
    wait()
    doc.waitForDone()
    check(ink.uniqueId() not in [n.uniqueId() for n in doc.rootNode().childNodes()],
          'trash deletes native selected layer with docker action disabled')
    undo()
    check(len(doc.rootNode().childNodes()) == count, 'trash deletion native undo')
    doc.setActiveNode(ink)
    wait()

    # Click a different row from the current selection: controls must target it.
    doc.setActiveNode(base)
    wait()
    QTest.mouseClick(tree.viewport(), Qt.LeftButton, pos=row_control(ink, 0))
    wait()
    check(not ink.visible() and base.visible(), 'row eye toggles clicked node only')
    QTest.mouseClick(tree.viewport(), Qt.LeftButton, pos=row_control(ink, 0))
    wait()
    check(ink.visible(), 'row eye restores visibility')
    QTest.mouseClick(tree.viewport(), Qt.LeftButton, pos=row_control(ink, 1))
    wait()
    check(ink.locked() and not remove.isEnabled(), 'row lock disables trash')
    check('Unlock' in remove.toolTip(), 'disabled trash explains layer or parent lock')
    QTest.mouseClick(tree.viewport(), Qt.LeftButton, pos=row_control(ink, 1))
    wait()
    check(not ink.locked() and remove.isEnabled(), 'row lock can unlock selected layer')
    QTest.mouseClick(tree.viewport(), Qt.LeftButton, pos=row_control(ink, 2))
    wait()
    check(ink.inheritAlpha(), 'row inherit-alpha changes native property')
    undo()
    check(not ink.inheritAlpha(), 'row inherit-alpha undo')
    QTest.mouseClick(tree.viewport(), Qt.LeftButton, pos=row_control(ink, 3))
    wait()
    check(ink.alphaLocked(), 'row alpha-lock changes native property')
    undo()
    check(not ink.alphaLocked(), 'row alpha-lock undo')

    before_label = ink.colorLabel()
    def choose_label(menu):
        action = menu.findChild(QAction,
                                'skrita_layer_color_label_6')
        check(action is not None, 'row label opens native colour choices directly')
        action.trigger()
    label_point = row_control(ink, 4)
    popup(choose_label, lambda: QTest.mouseClick(tree.viewport(), Qt.LeftButton,
                                               pos=label_point))
    check(ink.colorLabel() == 6, 'row colour label stored on native node')
    undo()
    check(ink.colorLabel() == before_label, 'colour-label native undo')

    doc.setActiveNode(base)
    wait()
    def edit_context(menu):
        check(menu.objectName() == 'skrita_layer_context_menu', 'right click opens layer context menu')
        check(doc.activeNode().uniqueId() == ink.uniqueId(), 'right click selects clicked layer before actions')
        percent = menu.findChild(QSpinBox, 'skrita_context_opacity_percent')
        check(percent is not None and percent.isEnabled(), 'context menu exposes opacity')
        check(any(a.text() == 'Delete layer' for a in menu.actions()), 'context menu exposes trash action')
        percent.setFocus()
        percent.selectAll()
        QTest.keyClicks(percent, '42')
        QTest.keyClick(percent, Qt.Key_Return)
    def right_click():
        index = find(ink.name())
        tree.scrollTo(index)
        rect = tree.visualRect(index)
        point = QPoint(rect.left()+60, rect.top()+16)
        QApplication.sendEvent(tree.viewport(), QContextMenuEvent(
            QContextMenuEvent.Mouse, point, tree.viewport().mapToGlobal(point)))
    popup(edit_context, right_click)
    check(ink.opacity() == round(42*255/100) and base.opacity() == 255,
          'context opacity edits right-clicked node only')
    undo()
    check(ink.opacity() == 255, 'context opacity native undo')

    spin = palette.findChild(QSpinBox, 'skrita_layer_opacity_percent')
    QTest.mouseClick(spin, Qt.LeftButton, pos=QPoint(spin.width()-10, spin.height()*3//4))
    wait()
    doc.waitForDone()
    check(ink.opacity() == round(99*255/100), 'visible opacity down arrow commits immediately')
    undo()
    check(ink.opacity() == 255, 'opacity-arrow native undo')
    check(sip.unwrapinstance(tree.model()) == model_address,
          'layer edits and undo retain the native model instance')

    # Run last: leave only the tested layer in this disposable document. Native
    # deletion must create a usable replacement and restore the original on Undo.
    for node in doc.rootNode().childNodes():
        if node.uniqueId() != ink.uniqueId():
            doc.rootNode().removeChildNode(node)
    doc.setActiveNode(ink)
    wait()
    QTest.mouseClick(remove, Qt.LeftButton)
    wait()
    doc.waitForDone()
    children = doc.rootNode().childNodes()
    check(len(children) == 1 and children[0].type() == 'paintlayer'
          and children[0].uniqueId() != ink.uniqueId(),
          'deleting final layer leaves a new native paint layer')
    undo()
    check([n.uniqueId() for n in doc.rootNode().childNodes()] == [ink.uniqueId()],
          'one Undo restores deleted final layer and removes replacement')
