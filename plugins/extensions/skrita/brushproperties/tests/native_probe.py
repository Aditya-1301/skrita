import json,traceback,xml.etree.ElementTree as ET
from pathlib import Path
from krita import Krita,Preset,ManagedColor
from PyQt5.QtCore import Qt,QPoint,QEvent,QTimer
from PyQt5.QtWidgets import QApplication,QWidget,QDoubleSpinBox,QSlider,QTabWidget,QListView,QCheckBox,QToolButton,QLineEdit,QToolBar,QStackedWidget,QAction
from PyQt5.QtGui import QColor,QKeyEvent
from PyQt5.QtTest import QTest

OUT=Path('/brush-properties-result');OUT.mkdir(exist_ok=True)
report={'checks':[]}
def check(name, condition, **details):
    report['checks'].append(dict(name=name,passed=bool(condition),**details))
    print(name,condition,details,flush=True)
    if not condition:raise AssertionError(name)
def settings(view):
    return {p.attrib['name']:p.text for p in ET.fromstring(Preset(view.currentBrushPreset()).toXML()).findall('.//param')}
def run(production=False):
    app=Krita.instance()
    docs=[]
    try:
        win=app.activeWindow() or app.openWindow();main=win.qwindow();main.resize(1440,1000);main.show();main.activateWindow()
        document=app.createDocument(480,360,'Brush Properties isolated test','RGBA','U8','sRGB-elle-V2-srgbtrc.icc',72)
        docs.append(document)
        ink=document.createNode('Brush Properties test ink','paintlayer');document.rootNode().addChildNode(ink,None);document.setActiveNode(ink)
        win.addView(document);app.setActiveDocument(document);document.setActiveNode(ink)
        QTest.qWait(1600)
        workspace=main.findChild(QToolBar,'skrita_compact_toolbar')
        is_skrita=lambda: workspace is not None and workspace.isVisible()
        QTest.qWait(500)
        action=app.action('skrita_open_brush_properties')
        check('native action registered',action is not None)
        panel=main.findChild(QWidget,'skrita_overlay_brush_properties')
        check('initially hidden child panel',panel is not None and panel.isHidden() and not panel.isWindow())
        view=win.activeView();presets=app.resources('preset')
        pixel=next((r for n,r in presets.items() if 'Basic-5' in n),None) or next(r for n,r in presets.items() if 'Pencil-2' in n)
        view.setCurrentBrushPreset(pixel);QTest.qWait(250)
        action.trigger();QTest.qWait(350)
        check('opens locally in Skrita',panel.isVisible() and is_skrita())
        panel.move(0,0);QTest.qWait(250)
        size_slider=panel.findChild(QSlider,'skrita_brush_properties_size_slider')
        hit=QApplication.widgetAt(size_slider.mapToGlobal(size_slider.rect().center()))
        check('real pointer hit belongs to properties above visible pucks',hit is size_slider or size_slider.isAncestorOf(hit),hit=hit.objectName() if hit else None)
        panel.move(360,70);QTest.qWait(100)
        size=panel.findChild(QDoubleSpinBox,'skrita_brush_properties_size')
        opacity=panel.findChild(QDoubleSpinBox,'skrita_brush_properties_opacity')
        flow=panel.findChild(QDoubleSpinBox,'skrita_brush_properties_flow')
        size.setValue(37.5);opacity.setValue(42.0);QTest.qWait(180)
        check('Basic numeric values update active brush immediately',abs(view.brushSize()-37.5)<.02 and abs(view.paintingOpacity()-.42)<.001,size=view.brushSize(),opacity=view.paintingOpacity())
        panel.findChild(QSlider,'skrita_brush_properties_opacity_slider').setValue(275);QTest.qWait(100)
        check('Basic slider updates active opacity',abs(view.paintingOpacity()-.275)<.001,opacity=view.paintingOpacity())
        view.setBrushSize(25.0);QTest.qWait(150)
        check('native changes synchronize Basic',abs(size.value()-25)<.01,ui=size.value())
        flow.setValue(36);QTest.qWait(150)
        check('verified Pixel flow is real',abs(float(settings(view).get('FlowValue','-1'))-.36)<.001,flow=settings(view).get('FlowValue'))
        panel.grab().save(str(OUT/'basic.png'))
        # Native preview receives live foreground state and never writes to the document.
        color=ManagedColor.fromQColor(QColor('#e02030'));view.setForeGroundColor(color)
        opacity.setValue(100);size.setValue(15);flow.setValue(100);QTest.qWait(100)
        scratch=panel.findChild(QWidget,'skrita_brush_properties_scratchpad')
        before=bytes(document.pixelData(0,0,480,360));document.setModified(False)
        p=QPoint(25,scratch.height()//2)
        QTest.mousePress(scratch,Qt.LeftButton,Qt.NoModifier,p)
        for x in range(30,min(240,scratch.width()-20),8):
            QTest.mouseMove(scratch,QPoint(x,p.y()),8)
        QTest.mouseRelease(scratch,Qt.LeftButton,Qt.NoModifier,QPoint(min(239,scratch.width()-21),p.y()));QTest.qWait(450)
        image=scratch.grab().toImage();image.save(str(OUT/'preview.png'))
        reds=sum(1 for y in range(image.height()) for x in range(image.width()) if (lambda c:c.red()>c.green()+40 and c.red()>c.blue()+30)(image.pixelColor(x,y)))
        check('native scratchpad paints with foreground color',reds>20,red_pixels=reds)
        check('scratchpad leaves document unchanged',bytes(document.pixelData(0,0,480,360))==before and not document.modified())
        # Advanced is the real selected-engine settings widget, with pressure/tip/spacing.
        tabs=panel.findChild(QTabWidget,'skrita_brush_properties_tabs');tabs.setCurrentIndex(1);QTest.qWait(300)
        engine=panel.findChild(QWidget,'skrita_brush_properties_engine')
        check('native Advanced settings created',engine is not None,engine_class=engine.metaObject().className() if engine else None)
        lists=engine.findChildren(QListView)
        options=next(l for l in lists if any('Spacing'==str(l.model().data(l.model().index(i,0))) for i in range(l.model().rowCount())))
        model=options.model();names=[str(model.data(model.index(i,0))) for i in range(model.rowCount())]
        report['pixel_options']=names
        check('Advanced exposes real tip spacing pressure size options',all(n in names for n in ['Brush Tip','Spacing','Size']))
        idx=next(model.index(i,0) for i in range(model.rowCount()) if str(model.data(model.index(i,0)))=='Size')
        old=settings(view).get('PressureSize')
        state=model.data(idx,Qt.CheckStateRole)
        check('native Size dynamics checkable',state is not None,state=state,old=old)
        model.setData(idx,Qt.Unchecked if int(state)==int(Qt.Checked) else Qt.Checked,Qt.CheckStateRole);QTest.qWait(200)
        new=settings(view).get('PressureSize')
        check('Advanced dynamics changes active preset',new!=old,before=old,after=new)
        panel.grab().save(str(OUT/'advanced-pixel.png'))
        if production:
            report['excluded'] = ['Global lock injection requires the instrumented test plugin']
        else:
            lock=app.action('skrita_test_lock_size');query=app.action('skrita_test_query_lock')
            check('native lock test hook registered',lock is not None and query is not None)
            lock.trigger();QTest.qWait(150)
            check('existing global lock found by new engine widget',model.data(idx,Qt.UserRole+4) is True)
            options.scrollTo(idx);QTest.mouseClick(options.viewport(),Qt.LeftButton,Qt.NoModifier,options.visualRect(idx).center());QTest.qWait(100)
            stack=engine.findChild(QStackedWidget)
            check('only locked option page is read-only',not stack.currentWidget().isEnabled() and model.data(idx,Qt.CheckStateRole) is None)
            flowidx=next(model.index(i,0) for i in range(model.rowCount()) if str(model.data(model.index(i,0)))=='Ratio')
            flowstate=model.data(flowidx,Qt.CheckStateRole)
            model.setData(flowidx,Qt.Unchecked if int(flowstate)==int(Qt.Checked) else Qt.Checked,Qt.CheckStateRole);QTest.qWait(150)
            query.trigger()
            check('unaffected native option usable and global lock preserved',query.isChecked() and settings(view).get('PressureSize')=='true')
            lock.trigger();QTest.qWait(150)
            check('removed external lock restores local option editing',model.data(idx,Qt.CheckStateRole) is not None)

        # Closing preserves live edits; uncommitted numeric text is discarded on Escape.
        tabs.setCurrentIndex(0);QTest.qWait(100)
        size.setValue(46.0);size.setFocus();size.selectAll();QTest.keyClicks(size,'999');QTest.keyClick(size,Qt.Key_Escape);QTest.qWait(100)
        check('Escape drops uncommitted Basic text and retains live changes',panel.isHidden() and abs(view.brushSize()-46)<.01,size=view.brushSize())
        action.trigger();QTest.qWait(100)
        check('reopen retains active brush values',abs(size.value()-46)<.01)
        # Change engine while the Advanced tab is open.
        smudge=next((r for n,r in presets.items() if 'Blender' in n and 'Smear' in n),None)
        if smudge is None:
            smudge=next(r for r in presets.values() if 'colorsmudge' in Preset(r).toXML())
        tabs.setCurrentIndex(1);view.setCurrentBrushPreset(smudge);QTest.qWait(400)
        engine=panel.findChild(QWidget,'skrita_brush_properties_engine')
        check('preset engine switch replaces native Advanced widget',engine is not None and 'colorsmudge' in Preset(view.currentBrushPreset()).toXML(),engine_class=engine.metaObject().className() if engine else None,preset=view.currentBrushPreset().name())
        tabs.setCurrentIndex(0);QTest.qWait(100)
        check('unsupported flow hidden for Color Smudge',flow.parentWidget().isHidden())
        tabs.setCurrentIndex(1);QTest.qWait(100);panel.grab().save(str(OUT/'advanced-smudge.png'))
        # Switch documents with panel open, then close the active document.
        tabs.setCurrentIndex(0);QTest.qWait(100)
        slider=panel.findChild(QSlider,'skrita_brush_properties_size_slider')
        QTest.mousePress(slider,Qt.LeftButton,Qt.NoModifier,slider.rect().center())
        d2=app.createDocument(300,200,'Second disposable document','RGBA','U8','sRGB-elle-V2-srgbtrc.icc',72)
        docs.append(d2);win.addView(d2);app.setActiveDocument(d2);QTest.qWait(600)
        check('document switch keeps local panel operational',panel.isVisible() and is_skrita() and panel.findChild(QWidget,'skrita_brush_properties_engine') is not None)
        size.setValue(18.0);QTest.qWait(100)
        check('Basic applies to current document view',abs(win.activeView().brushSize()-18)<.02)
        QTest.mouseMove(slider,QPoint(slider.width()-5,slider.height()//2),20)
        QTest.mouseRelease(slider,Qt.LeftButton,Qt.NoModifier,QPoint(slider.width()-5,slider.height()//2));QTest.qWait(100)
        check('abandoned Basic drag cannot modify switched document',abs(win.activeView().brushSize()-18)<.02,size=win.activeView().brushSize())
        d2.setModified(False);d2.close();QTest.qWait(400)
        check('closing document rebinds without leaving Skrita',is_skrita())
        panel.findChild(QToolButton,'skrita_brush_properties_close').click();QTest.qWait(150)
        check('close hides only the local panel',panel.isHidden() and is_skrita())
        favourites=main.findChild(QWidget,'skrita_overlay_favourites')
        if favourites.isHidden():main.findChild(QAction,'skrita_toggle_favourites').trigger()
        view.setVisible();app.setActiveDocument(document);document.setActiveNode(ink);QTest.qWait(200)
        libraryButton=main.findChild(QToolButton,'skrita_brush_library_button')
        check('favourites library button usable',libraryButton.isVisible() and libraryButton.isEnabled(),grabber=QWidget.mouseGrabber().objectName() if QWidget.mouseGrabber() else None,visible=libraryButton.isVisible(),enabled=libraryButton.isEnabled(),node=document.activeNode().name())
        QTest.mouseClick(libraryButton,Qt.LeftButton);QTest.qWait(300)
        library=main.findChild(QWidget,'skrita_overlay_brush_library')
        check('real Brush Library opens beside properties',library is not None and library.isVisible())
        libraryProperties=next(b for b in library.findChildren(QToolButton) if b.accessibleName()=='Brush Properties')
        hit=QApplication.widgetAt(libraryProperties.mapToGlobal(libraryProperties.rect().center()))
        check('real library Properties button receives pointer hits',hit is libraryProperties or libraryProperties.isAncestorOf(hit))
        QTest.mouseClick(libraryProperties,Qt.LeftButton);QTest.qWait(300)
        check('real library action opens real Properties panel locally',panel.isVisible() and library.isHidden() and is_skrita())
        close=panel.findChild(QToolButton,'skrita_brush_properties_close')
        hit=QApplication.widgetAt(close.mapToGlobal(close.rect().center()))
        check('Properties remains topmost after library queued refresh',hit is close or close.isAncestorOf(hit))
        QTest.mouseClick(close,Qt.LeftButton);QTest.qWait(150)
        check('closing Properties after library preserves Skrita',panel.isHidden() and library.isHidden() and is_skrita())
        report['passed']=True
    except Exception:
        report['passed']=False;report['error']=traceback.format_exc();print(report['error'],flush=True)
    finally:
        for d in docs:
            try:d.setModified(False)
            except Exception:pass
        (OUT/'report.json').write_text(json.dumps(report,indent=2))
        QTimer.singleShot(100,lambda:app.action('file_quit').trigger())
