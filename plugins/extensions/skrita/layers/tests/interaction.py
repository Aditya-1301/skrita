# SPDX-License-Identifier: GPL-2.0-or-later
"""Pointer/keyboard tests run inside the real Qt5 Krita process under Xvfb."""
import ctypes, json, os, traceback
from pathlib import Path
from krita import Krita
from PyQt5 import sip
from PyQt5.QtCore import Qt, QObject, QPoint, QTimer
from PyQt5.QtWidgets import QApplication,QWidget,QToolButton,QPushButton,QCheckBox,QComboBox,QSpinBox,QSlider,QStackedWidget,QDockWidget,QToolBar,QAction,QScrollArea
from PyQt5.QtTest import QTest

checks=[]
def check(value,name):
    checks.append({'name':name,'passed':bool(value)})
    print(('PASS ' if value else 'FAIL ')+name,flush=True)
    if not value:raise AssertionError(name)
def wait():QTest.qWait(350)
def run(args=None):
    app=Krita.instance();out=Path('/layers-result');out.mkdir(exist_ok=True)
    try:
        win=app.activeWindow() or app.openWindow();main=win.qwindow();main.resize(1440,1000);main.show()
        doc=app.createDocument(128,128,'Disposable layer controls test','RGBA','U8','sRGB-elle-V2-srgbtrc.icc',72)
        base=doc.createNode('Base','paintlayer');doc.rootNode().addChildNode(base,None)
        ink=doc.createNode('Ink','paintlayer');doc.rootNode().addChildNode(ink,None)
        doc.refreshProjection();doc.waitForDone();win.addView(doc);app.setActiveDocument(doc);doc.setActiveNode(ink);wait()
        toggle=app.action('skrita_toggle_workspace')
        if toggle and not toggle.isChecked():toggle.trigger()
        wait();app.action('skrita_reset_layout').trigger();wait()
        palette=main.findChild(QWidget,'skrita_overlay_layers')
        if not palette.isVisible():main.findChild(QAction,'skrita_toggle_layers').trigger()
        palette.raise_();wait()
        lib=ctypes.CDLL('/opt/skrita/lib/x86_64-linux-gnu/kritaplugins/kritaskrita.so')
        instrumented = os.environ.get('SKRITA_PRODUCTION_PROBE') != '1'
        if instrumented:
            lib.skritaLayersTestActive.argtypes=[ctypes.c_void_p];lib.skritaLayersTestActive.restype=ctypes.c_bool
        def simplified(label):
            if instrumented:
                check(lib.skritaLayersTestActive(sip.unwrapinstance(main)),label+' m_active true')
            else:
                check(main.property('skrita_document_presentation') and palette.isVisible(),
                      label+' production Skrita presentation and palette active')
            check(not any(d.isVisible() for d in main.findChildren(QDockWidget)),label+' no native dock panels')
            check(not main.menuBar().isVisible(),label+' native menubar hidden')
            check(sorted(t.objectName() for t in main.findChildren(QToolBar) if t.isVisible())==['skrita_compact_toolbar', 'skrita_menu_bar'],label+' only Skrita menu and toolbar')
        more=next(b for b in palette.findChildren(QToolButton) if b.accessibleName()=='Layer actions')
        # Open the real menu with a pointer, then activate its advanced row.
        menu=more.menu();action=next(a for a in menu.actions() if a.text()=='Advanced layer controls')
        QTimer.singleShot(150,lambda:QTest.mouseClick(menu,Qt.LeftButton,pos=menu.actionGeometry(action).center()))
        QTest.mouseClick(more,Qt.LeftButton);wait()
        check(palette.findChild(QStackedWidget,'skrita_layer_pages').currentIndex()==1,'Advanced opens child controls page')
        scroll=palette.findChild(QScrollArea)
        def click(button):
            scroll.ensureWidgetVisible(button);wait()
            check(not button.visibleRegion().isEmpty(),'control visible: '+button.text())
            QTest.mouseClick(button,Qt.LeftButton);wait();doc.waitForDone()
        palette.grab().save(str(out/'advanced-initial.png'))
        simplified('Advanced opened')
        spin=palette.findChild(QSpinBox,'skrita_layer_opacity_percent');slider=palette.findChild(QSlider,'skrita_layer_opacity_slider')
        before=ink.opacity();spin.setFocus();spin.selectAll();QTest.keyClicks(spin,'37');QTest.keyClick(spin,Qt.Key_Return);wait();doc.waitForDone()
        check(ink.opacity()==round(37*255/100),'percent entry changes native opacity')
        app.action('edit_undo').trigger();wait();doc.waitForDone();check(ink.opacity()==before,'percent opacity native undo')
        check(spin.value()==100 and slider.value()==100,'undo refreshes percent and slider')
        QTest.mousePress(slider,Qt.LeftButton,pos=QPoint(slider.width()//4,slider.height()//2))
        QTest.mouseMove(slider,QPoint(slider.width()//3,slider.height()//2));wait()
        check(ink.opacity()==before,'slider drag defers commit')
        QTest.mouseRelease(slider,Qt.LeftButton,pos=QPoint(slider.width()//3,slider.height()//2));wait();doc.waitForDone()
        check(ink.opacity()!=before and ink.opacity()==(spin.value()*255+50)//100,'slider release updates native opacity and percent')
        app.action('edit_undo').trigger();wait();doc.waitForDone();check(ink.opacity()==before,'single undo restores entire opacity drag')
        QTest.mousePress(slider,Qt.LeftButton,pos=QPoint(slider.width()//4,slider.height()//2));QTest.keyClick(slider,Qt.Key_Escape);wait()
        check(ink.opacity()==before and not slider.isSliderDown() and slider.value()==100,'Escape cancels opacity drag')
        QTest.mouseRelease(slider,Qt.LeftButton);wait()
        QTest.mousePress(slider,Qt.LeftButton,pos=QPoint(slider.width()//4,slider.height()//2));doc.setActiveNode(base);wait()
        QTest.mouseRelease(slider,Qt.LeftButton);wait()
        check(ink.opacity()==before and base.opacity()==255 and not slider.isSliderDown(),'selection change cancels opacity drag without editing either node')
        doc.setActiveNode(ink);wait()
        combo=palette.findChild(QComboBox,'skrita_layer_blend_mode')
        target=next(i for i in range(combo.count()) if combo.itemText(i)=='Multiply')
        QTest.mouseClick(combo,Qt.LeftButton);wait();index=combo.model().index(target,0);combo.view().scrollTo(index);wait()
        rect=combo.view().visualRect(index)
        check(rect.isValid() and not rect.isEmpty(),'Multiply visible in native supported mode popup')
        QTest.mouseClick(combo.view().viewport(),Qt.LeftButton,pos=rect.center());wait();doc.waitForDone()
        check(ink.blendingMode()=='multiply','blend mode selection changes native node')
        app.action('edit_undo').trigger();wait();doc.waitForDone();check(ink.blendingMode()=='normal','blend mode native undo')
        simplified('After edits and undo')
        controls={b.text():b for b in palette.findChildren(QCheckBox)}
        QTest.mouseClick(controls['Locked'],Qt.LeftButton);wait();check(ink.locked(),'lock updates native property')
        check(not spin.isEnabled() and not combo.isEnabled(),'locked node disables opacity and blend')
        QTest.mouseClick(controls['Locked'],Qt.LeftButton);wait();check(not ink.locked(),'locked node can be unlocked')
        QTest.mouseClick(controls['Visible'],Qt.LeftButton);wait();check(not ink.visible(),'visibility updates native property')
        QTest.mouseClick(controls['Visible'],Qt.LeftButton);wait()
        check(controls['Inherit alpha'].isEnabled() and controls['Lock alpha'].isEnabled(),'paint layer exposes alpha controls')
        click(controls['Inherit alpha']);check(ink.inheritAlpha(),'inherit alpha updates native property')
        app.action('edit_undo').trigger();wait();doc.waitForDone();check(not ink.inheritAlpha(),'inherit alpha native undo')
        click(controls['Lock alpha']);check(ink.alphaLocked(),'alpha lock updates native property')
        app.action('edit_undo').trigger();wait();doc.waitForDone();check(not ink.alphaLocked(),'alpha lock native undo')
        group=doc.createGroupLayer('Advanced group');doc.rootNode().addChildNode(group,None)
        # A bare createNode('transparencymask') lacks a pixel selection.
        # Use the real command so the fixture also supports native KRA autosave.
        doc.setActiveNode(ink);wait()
        menu.aboutToShow.emit()
        add_mask=menu.findChild(QAction,'skrita_layer_extra_add_new_transparency_mask')
        check(add_mask and add_mask.isEnabled(),'layer menu enables native transparency mask')
        add_mask.trigger();wait();doc.waitForDone()
        mask=next(n for n in ink.childNodes() if n.type()=='transparencymask')
        doc.setActiveNode(mask);wait()
        check(not spin.isEnabled() and not combo.isEnabled(),'transparency mask disables opacity and blend')
        check(not controls['Inherit alpha'].isEnabled() and not controls['Lock alpha'].isEnabled(),'mask disables unsupported alpha properties')
        doc.setActiveNode(group);wait();group.setPassThroughMode(True);doc.waitForDone();doc.activeNode();QTest.qWait(1200)
        check(not combo.isEnabled(),'pass-through group disables blend selector')
        check(mask.type()=='transparencymask' and group.type()=='grouplayer','advanced node types remain intact')
        simplified('Advanced nodes')
        doc.setActiveNode(ink);wait()
        # Native duplicate/delete buttons, using actual pointer clicks.
        dup=next(b for b in palette.findChildren(QToolButton) if b.accessibleName()=='Duplicate layer')
        count=len(doc.rootNode().childNodes());QTest.mouseClick(dup,Qt.LeftButton);wait();doc.waitForDone()
        check(len(doc.rootNode().childNodes())==count+1,'duplicate uses native node action')
        app.action('edit_undo').trigger();wait();doc.waitForDone();check(len(doc.rootNode().childNodes())==count,'duplicate native undo')
        doc.setActiveNode(ink);wait()
        buttons={b.text():b for b in palette.findChildren(QPushButton)}
        count=len(doc.rootNode().childNodes());click(buttons['New group']);wait()
        check(len(doc.rootNode().childNodes())==count+1,'new group uses native action')
        app.action('edit_undo').trigger();wait();doc.waitForDone();check(len(doc.rootNode().childNodes())==count,'new group native undo')
        doc.setActiveNode(ink);wait();click(buttons['Group selected layers']);QTest.qWait(1200);doc.waitForDone()
        check(ink.parentNode().uniqueId()!=doc.rootNode().uniqueId() and ink.parentNode().type()=='grouplayer','group selected layer uses native node action')
        grouped=ink.parentNode();doc.setActiveNode(grouped);wait();click(buttons['Ungroup']);QTest.qWait(1200);doc.waitForDone()
        check(ink.parentNode().uniqueId()==doc.rootNode().uniqueId(),'ungroup uses native node action')
        app.action('edit_undo').trigger();wait();doc.waitForDone();check(ink.parentNode().uniqueId()==grouped.uniqueId(),'ungroup native undo')
        doc.setActiveNode(grouped);wait()
        merge_group=next(b for b in palette.findChildren(QPushButton) if b.text()=='Merge group')
        click(merge_group);wait();doc.waitForDone()
        check(doc.activeNode().type()=='paintlayer' and grouped.uniqueId() not in [n.uniqueId() for n in doc.rootNode().childNodes()],'explicit merge group uses native rasterization')
        app.action('edit_undo').trigger();wait();doc.waitForDone();check(ink.parentNode().uniqueId()==grouped.uniqueId(),'merge group undo restores original group and mask-bearing layer')
        app.action('edit_undo').trigger();wait();doc.waitForDone();check(ink.parentNode().uniqueId()==doc.rootNode().uniqueId(),'grouping native undo')
        doc.setActiveNode(ink);wait();count=len(doc.rootNode().childNodes())
        click(buttons['Delete layer']);check(len(doc.rootNode().childNodes())==count-1,'delete uses native node action')
        app.action('edit_undo').trigger();wait();doc.waitForDone();check(len(doc.rootNode().childNodes())==count,'delete native undo')
        doc.setActiveNode(ink);wait()
        merge=next(b for b in palette.findChildren(QPushButton) if b.text()=='Merge with layer below')
        click(merge);wait();doc.waitForDone();check(len(doc.rootNode().childNodes())==count-1,'merge below uses native node action')
        app.action('edit_undo').trigger();wait();doc.waitForDone();check(len(doc.rootNode().childNodes())==count,'merge native undo')
        simplified('After structural actions')
        scroll.ensureWidgetVisible(combo);wait()
        check(not combo.visibleRegion().isEmpty(),'advanced blend control visible after structural undo')
        main.grab().save(str(out/'advanced-controls.png'))
        from feedback import run as feedback_regressions
        feedback_regressions(app, doc, palette, base, ink, check, wait)
        (out/'result.json').write_text(json.dumps({'status':'passed','checks':checks},indent=2))
    except Exception:
        (out/'result.json').write_text(json.dumps({'status':'failed','checks':checks,'error':traceback.format_exc()},indent=2));print(traceback.format_exc(),flush=True)
    finally:
        for d in app.documents():d.setModified(False)
