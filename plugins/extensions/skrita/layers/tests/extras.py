# SPDX-License-Identifier: GPL-2.0-or-later
"""Optional in-process probe. Run only in the parent's disposable GUI test session.

This module neither builds nor launches Krita. run(output_dir) uses the real
integrated layer palette and creates/closes only its own disposable documents.
"""
import json
from pathlib import Path

from krita import Krita
from PyQt5.QtCore import QByteArray, Qt
from PyQt5.QtGui import QColor
from PyQt5.QtTest import QTest
from PyQt5.QtWidgets import QAction, QColorDialog, QDialog, QMenu, QPushButton, QWidget


def run(output_dir):
    app = Krita.instance()
    window = app.activeWindow()
    if window is None:
        raise RuntimeError('Run inside an existing isolated Krita test window.')
    main = window.qwindow()
    output = Path(output_dir)
    output.mkdir(parents=True, exist_ok=True)
    report = {'passed': False, 'checks': []}
    owned = []
    original = app.activeDocument()

    def check(value, name):
        report['checks'].append({'name': name, 'passed': bool(value)})
        if not value:
            raise AssertionError(name)

    def settle(document=None):
        QTest.qWait(500)
        if document is not None:
            document.waitForDone()
        QTest.qWait(100)

    try:
        doc = app.createDocument(32, 32, 'Disposable layer extras', 'RGBA', 'U8',
                                 'sRGB-elle-V2-srgbtrc.icc', 72)
        owned.append(doc)
        doc.setBatchmode(True)
        window.addView(doc)
        app.setActiveDocument(doc)
        paint = doc.createNode('Extras ink', 'paintlayer')
        doc.rootNode().addChildNode(paint, None)
        paint.setPixelData(QByteArray(b'\x20\x60\xc0\xff' * 32 * 32), 0, 0, 32, 32)
        doc.setActiveNode(paint)
        doc.refreshProjection()
        settle(doc)
        workspace = app.action('skrita_toggle_workspace')
        if workspace and not workspace.isChecked():
            workspace.trigger()
        settle(doc)
        palette = main.findChild(QWidget, 'skrita_overlay_layers')
        check(palette is not None, 'integrated layer palette exists')
        if not palette.isVisible():
            toggle = app.action('skrita_toggle_layers')
            check(toggle is not None, 'layer palette visibility action exists')
            toggle.trigger()
        settle(doc)
        button = palette.findChild(QPushButton, 'skrita_background_button')
        check(button is not None and button.isEnabled(), 'production background button is enabled')
        menus = [m for m in palette.findChildren(QMenu)
                 if bool(m.property('skrita_layer_extras_added'))]
        check(bool(menus), 'persistent menu contains extras')
        menu = menus[0]

        def action(action_id):
            result = menu.findChild(QAction, 'skrita_layer_extra_' + action_id)
            check(result is not None, 'proxy exists: ' + action_id)
            return result

        def refresh():
            menu.aboutToShow.emit()

        def trigger(action_id):
            refresh()
            item = action(action_id)
            check(item.isEnabled(), 'proxy is enabled: ' + action_id)
            item.trigger()
            # waitForDone ends the filter preview stroke and accepts its dialog.
            settle(None if action_id.startswith('krita_filter_') else doc)

        def background_dialog():
            QTest.mouseClick(button, Qt.LeftButton)
            settle(doc)
            dialog = main.findChild(QColorDialog, 'skrita_background_dialog')
            check(dialog is not None and dialog.isVisible(), 'background dialog opens from production button')
            check(dialog.testOption(QColorDialog.ShowAlphaChannel), 'background dialog exposes alpha')
            return dialog

        layer_count = len(doc.rootNode().childNodes())
        original_color = doc.backgroundColor()
        check(doc.saveAs(str(output / 'cancel-baseline.kra')), 'save clean baseline')
        settle(doc)
        dialog = background_dialog()
        dialog.setCurrentColor(QColor(40, 80, 120, 128))
        dialog.reject()
        settle(doc)
        check(doc.backgroundColor() == original_color, 'background cancel leaves colour unchanged')
        check(not doc.modified(), 'background cancel leaves clean document clean')
        chosen = QColor(40, 80, 120, 128)
        dialog = background_dialog()
        dialog.setCurrentColor(chosen)
        dialog.accept()
        settle(doc)
        check(doc.backgroundColor() == chosen, 'accepted partial-alpha background is native projection colour')
        check(len(doc.rootNode().childNodes()) == layer_count, 'background creates no layer')
        app.action('edit_undo').trigger()
        settle(doc)
        check(doc.backgroundColor() == original_color, 'background has native undo')
        app.action('edit_redo').trigger()
        settle(doc)
        check(doc.backgroundColor() == chosen, 'background has native redo')
        saved = output / 'partial-alpha.kra'
        check(doc.saveAs(str(saved)), 'save partial-alpha KRA')
        settle(doc)
        reopened = app.openDocument(str(saved))
        check(reopened is not None, 'reopen partial-alpha KRA')
        owned.append(reopened)
        settle(reopened)
        check(reopened.backgroundColor() == chosen, 'KRA preserves partial-alpha background')
        check(len(reopened.rootNode().childNodes()) == layer_count, 'KRA round-trip adds no layer')
        transparent = menu.findChild(QAction, 'skrita_background_transparent')
        check(transparent is not None, 'transparent background shortcut exists')
        transparent.trigger()
        settle(doc)
        check(doc.backgroundColor().alpha() == 0, 'transparent shortcut sets native alpha to zero')
        check(len(doc.rootNode().childNodes()) == layer_count, 'transparent shortcut creates no layer')

        doc.setActiveNode(paint)
        settle(doc)
        for action_id, getter in [('toggle_layer_alpha_lock', paint.alphaLocked),
                                  ('toggle_layer_inherit_alpha', paint.inheritAlpha)]:
            before = getter()
            trigger(action_id)
            check(getter() != before, 'native alpha property changed: ' + action_id)
            refresh()
            check(action(action_id).isChecked() == getter(), 'checked state follows property: ' + action_id)
            app.action('edit_undo').trigger()
            settle(doc)
            refresh()
            check(getter() == before, 'native property undo: ' + action_id)
            check(action(action_id).isChecked() == before, 'checked state follows undo: ' + action_id)

        child_count = len(paint.childNodes())
        trigger('add_new_transparency_mask')
        check(len(paint.childNodes()) == child_count + 1, 'mask is attached to the selected layer')
        mask = next(n for n in paint.childNodes() if n.type() == 'transparencymask')
        doc.setActiveNode(mask)
        settle(doc)
        refresh()
        for action_id in ['krita_filter_hsvadjustment', 'add_new_transparency_mask',
                          'split_alpha_into_mask', 'toggle_layer_alpha_lock']:
            check(not action(action_id).isEnabled(), 'mask disables unsupported layer action: ' + action_id)
        app.action('edit_undo').trigger()
        settle(doc)
        check(len(paint.childNodes()) == child_count, 'transparency mask creation has native undo')

        doc.setActiveNode(paint)
        settle(doc)
        pixels = bytes(paint.pixelData(0, 0, 32, 32))
        trigger('krita_filter_hsvadjustment')
        dialogs = [d for d in main.findChildren(QDialog)
                   if d.isVisible() and d.metaObject().className() == 'KisDlgFilter']
        check(bool(dialogs), 'Hue/Saturation opens the native filter dialog')
        dialogs[0].reject()
        settle(doc)
        check(bytes(paint.pixelData(0, 0, 32, 32)) == pixels, 'filter cancellation preserves original pixels')
        paint.setLocked(True)
        settle(doc)
        refresh()
        check(not action('krita_filter_hsvadjustment').isEnabled(), 'locked layer disables filters')
        check(not action('add_new_transparency_mask').isEnabled(), 'locked layer disables mask creation')
        paint.setLocked(False)
        report['passed'] = True
        return report
    finally:
        for dialog in main.findChildren(QColorDialog, 'skrita_background_dialog'):
            dialog.reject()
        for document in reversed(owned):
            document.waitForDone()
            document.setModified(False)
            document.close()
            settle()
        if original is not None:
            app.setActiveDocument(original)
        (output / 'result.json').write_text(json.dumps(report, indent=2) + '\n')
