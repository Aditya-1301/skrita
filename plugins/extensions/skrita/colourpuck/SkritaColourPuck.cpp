// SPDX-License-Identifier: GPL-2.0-or-later
#include "../FloatingPanel.h"
#include "SkritaColourPuck.h"
#include "ColourInteraction.h"
#include "../brushes/PaletteStyle.h"
#include "SkritaWorkspace.h"
#include <KisViewManager.h>
#include <KisDocument.h>
#include <kis_canvas2.h>
#include <kis_canvas_resource_provider.h>
#include <kis_node.h>
#include <kis_node_manager.h>
#include <KoColor.h>
#include <KoColorSpaceRegistry.h>
#include <KoColorDisplayRendererInterface.h>
#include <KoToolManager.h>
#include <QApplication>
#include <QElapsedTimer>
#include <QRegion>
#include <QSignalBlocker>
#include <QFrame>
#include <QScrollArea>
#include <QImage>
#include <QLineF>
#include <QPushButton>
#include <QCheckBox>
#include <QLineEdit>
#include <QLabel>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPainter>
#include <QMouseEvent>
#include <QTabletEvent>
#include <QKeyEvent>
#include <QTimer>
#include <QtMath>
#include <functional>

namespace {
class ColourFace : public QPushButton {
public:
    explicit ColourFace(QWidget *p) : QPushButton(p) {
        setAccessibleName(tr("Foreground colour puck"));
        setToolTip(tr("Drag left or right for saturation, up or down for lightness. Tap for the colour wheel. Move using the bottom bar."));
        setCheckable(true);
    }
    QColor color = Qt::black;
    bool erasing = false, penDown = false;
    qint64 pointer = 0;
    bool event(QEvent *e) override {
        if (e->type()==QEvent::TabletPress || e->type()==QEvent::TabletMove || e->type()==QEvent::TabletRelease) {
            auto *t=static_cast<QTabletEvent*>(e);
            if(e->type()==QEvent::TabletPress && !penDown && t->button()==Qt::LeftButton && !(t->buttons() & ~Qt::LeftButton)) {penDown=true;pointer=t->uniqueId();setDown(true);}
            else if(e->type()==QEvent::TabletRelease && penDown && t->uniqueId()==pointer && t->button()==Qt::LeftButton) {
                penDown=false;setDown(false);if(rect().contains(t->pos()))click();
            }
            e->accept();return true;
        }
        if(e->type()==QEvent::Hide || e->type()==QEvent::WindowDeactivate){penDown=false;setDown(false);}
        return QPushButton::event(e);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this); SkritaVisual::puck(p,QRectF(2,2,102,102),hasFocus() || isChecked());
        QConicalGradient ring(53,53,0);
        for(int i=0;i<=12;++i) ring.setColorAt(i/12.,QColor::fromHsv((i*30)%360,210,225));
        p.setPen(QPen(QBrush(ring),3));p.setBrush(color);p.drawEllipse(QRectF(13,13,80,80));
        if (isChecked()) { p.setPen(QPen(QColor("#54788e"),3));p.setBrush(Qt::NoBrush);p.drawEllipse(QRectF(5,5,96,96)); }
        p.setPen(color.lightness() < 128 ? Qt::white : Qt::black);
        QFont f=font();f.setPixelSize(12);f.setBold(true);p.setFont(f);
        p.drawText(QRect(15,40,76,25),Qt::AlignCenter,erasing ? tr("Eraser") : tr("Colour"));
    }
};
class PuckGrip : public QPushButton {
public:
    using QPushButton::QPushButton;
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);p.setPen(QPen(QColor("#8f9698"),1.4));p.drawLine(46,6,60,6);
    }
};
QPushButton *button(const QString &text, QWidget *parent) {
    auto *b = new QPushButton(text, parent);
    b->setMinimumSize(44,44); b->setAccessibleName(text); return b;
}
// Logical coordinates only. A press owns its complete sequence, including tablets.
class Wheel : public QWidget {
public:
    std::function<void(QColor)> changed;
    std::function<void()> cancelled;
    std::function<QColor(QColor)> display;
    QColor value = Qt::black;
    bool down = false, tablet = false;
    int region = 0;
    qint64 pointer = 0;
    QElapsedTimer lastTablet;
    Wheel(QWidget *p): QWidget(p) { setFixedSize(240,240); setFocusPolicy(Qt::StrongFocus); setAccessibleName("Hue ring and saturation/lightness diamond"); }
    int hue = 0;
    static QColor diamond(int hue, double x, double y) {
        const double light = qBound(0., .5-y/140., 1.);
        const double halfWidth = qMax(1., 70.-qAbs(y));
        return QColor::fromHslF(hue/360., qBound(0., .5+x/(2*halfWidth), 1.), light);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
        QConicalGradient ring(120,120,0);
        for (int i=0;i<=12;++i) ring.setColorAt(i/12.0,display?display(QColor::fromHsv((i*30)%360,255,255)):QColor::fromHsv((i*30)%360,255,255));
        p.setPen(QPen(QBrush(ring),44)); p.drawEllipse(QPointF(120,120),96,96);
        QImage field(141,141,QImage::Format_ARGB32);
        field.fill(Qt::transparent);
        for (int y=-70; y<=70; ++y) {
            const int width = 70-qAbs(y);
            for (int x=-width; x<=width; ++x) {
                const QColor c = diamond(hue,x,y);
                field.setPixelColor(x+70,y+70,display ? display(c) : c);
            }
        }
        p.drawImage(50,50,field);
        const double y = 140*(.5-value.lightnessF());
        const QPointF marker(120+(70-qAbs(y))*(2*value.hslSaturationF()-1),120+y);
        p.setPen(QPen(Qt::black,4));p.setBrush(Qt::NoBrush);
        p.drawEllipse(marker,5,5);
        p.setPen(QPen(Qt::white,2));
        p.drawEllipse(marker,5,5);
        const double a=qDegreesToRadians(double(hue));
        p.drawEllipse(QPointF(120+96*qCos(a),120-96*qSin(a)),6,6);
    }
    void adjust(QPointF pos) {
        if(region==1) {
            hue=(qRound(qRadiansToDegrees(qAtan2(120-pos.y(),pos.x()-120)))+360)%360;
            const auto sv=SkritaColour::visibleHue(value.hsvSaturationF(),value.valueF());
            value.setHsvF(hue/360.0,sv.saturation,sv.value);
        } else value=diamond(hue,pos.x()-120,pos.y()-120);
        update(); if(changed) changed(value);
    }
    bool event(QEvent *e) override {
        const bool tp=e->type()==QEvent::TabletPress, tm=e->type()==QEvent::TabletMove, tr=e->type()==QEvent::TabletRelease;
        const bool mp=e->type()==QEvent::MouseButtonPress, mm=e->type()==QEvent::MouseMove, mr=e->type()==QEvent::MouseButtonRelease;
        if(tp||tm||tr||mp||mm||mr) {
            if (tp||tm||tr) lastTablet.restart();
            if (mp||mm||mr) {
                auto *m=static_cast<QMouseEvent*>(e);
                if (tablet || (m->source()!=Qt::MouseEventNotSynthesized && lastTablet.isValid() && lastTablet.elapsed()<250)) {e->accept();return true;}
            }
            QPointF pos=(tp||tm||tr)?static_cast<QTabletEvent*>(e)->posF():static_cast<QMouseEvent*>(e)->localPos();
            if(tp||mp) {
                const auto button=tp?static_cast<QTabletEvent*>(e)->button():static_cast<QMouseEvent*>(e)->button();
                const auto buttons=tp?static_cast<QTabletEvent*>(e)->buttons():static_cast<QMouseEvent*>(e)->buttons();
                if (down || button!=Qt::LeftButton || (buttons & ~Qt::LeftButton)) {e->accept();return true;}
                tablet=tp;
                if(tp) pointer=static_cast<QTabletEvent*>(e)->uniqueId();
                const double radius=QLineF(pos,QPointF(120,120)).length();
                region=(pos-QPointF(120,120)).manhattanLength()<=70?2:(radius>=74 && radius<=120?1:0);
                down=region!=0;
                if(down){
                    if (!tablet) {grabMouse();if(mouseGrabber()!=this){down=false;e->accept();return true;}}
                    setFocus();adjust(pos);
                }
            } else if(down && (tablet == (tm||tr))) {
                if (tablet && static_cast<QTabletEvent*>(e)->uniqueId()!=pointer) {e->accept();return true;}
                if(tm||mm) adjust(pos);
                else if ((tr && static_cast<QTabletEvent*>(e)->button()==Qt::LeftButton) || (mr && static_cast<QMouseEvent*>(e)->button()==Qt::LeftButton)) {
                    adjust(pos);down=false;tablet=false;if(mouseGrabber()==this)releaseMouse();
                }
            }
            e->accept();return true;
        }
        if(e->type()==QEvent::UngrabMouse && down) {down=false;if(cancelled)cancelled();}
        return QWidget::event(e);
    }
};
}

struct SkritaColourPuck::Private {
    QPointer<SkritaWorkspace> workspace;
    QPointer<KisViewManager> view;
    QPointer<KisDocument> document;
    QPointer<QWidget> focus, canvas;
    QPointer<QWidget> puck;
    QPointer<QFrame> panel;
    Skrita::PanelGrip *panelGrip = nullptr;
    QPointer<QPushButton> swatch, previous, current, grip, apply;
    QElapsedTimer lastTablet;
    qint64 movePointer=0;
    bool moveTablet=false, tailTablet=false;
    qint64 tailPointer=0;
    QPointer<Wheel> wheel;
    QPointer<QLineEdit> entry;
    QPointer<QCheckBox> erase;
    KoColor original;
    bool registered=false;
    bool originalErase=false, editing=false, moving=false, sampling=false, writing=false, consumeRelease=false;
    QPoint origin, press;
    bool adjusting=false, adjustPen=false, adjustErase=false;
    int axis=0;
    KoColor startColour;
    QPoint startPoint;
    qint64 adjustId=0;
    QPointer<KisDocument> adjustDoc;
    void endAdjustment(bool restore) {
        if (!adjusting) return;
        if (restore) {
            consumeRelease=true;
            tailTablet=adjustPen;
            tailPointer=adjustId;
        }
        adjusting=false;
        swatch->setDown(false);
        if (QWidget::mouseGrabber()==swatch) swatch->releaseMouse();
        if (restore && axis && workspace && adjustDoc && workspace->activeDocument()==adjustDoc && resources()) {
            resources()->setFGColor(startColour);
            resources()->setEraserMode(adjustErase);
        }
        adjustDoc.clear();
    }
    QString tool;
    bool editable() const {
        return workspace && workspace->isActive() && view && workspace->activeDocument() && workspace->activeDocument()->isReadWrite()
            && view->activeNode() && view->activeNode()->hasEditablePaintDevice() && resources() && view->canvasBase();
    }
    KisCanvasResourceProvider *resources() const { return view?view->canvasResourceProvider():nullptr; }
    void sync(bool refreshEntry = true) {
        if(!resources() || !puck || !panel || !swatch || !current || !wheel || !entry || !erase) return;
        const KoColor color=resources()->fgColor();
        auto *renderer=view->canvasBase()?view->canvasBase()->displayRendererInterface():nullptr;
        QColor shown=renderer?renderer->toQColor(color):color.toQColor();
        auto *face=static_cast<ColourFace*>(swatch.data());
        face->color=shown;face->erasing=resources()->eraserMode();
        swatch->setChecked(editing);swatch->update();
        swatch->setAccessibleDescription(q->tr("Foreground %1. %2. Selector %3.").arg(color.toQColor().name(),face->erasing?q->tr("Eraser on"):q->tr("Paint colour on"),editing?q->tr("open"):q->tr("closed")));
        const QString style = QString("background-color:%1; color:%2").arg(shown.name(),shown.lightness()<128?"white":"black");
        if (current->styleSheet() != style) current->setStyleSheet(style);
        const int currentHue = color.toQColor().hslHue();
        if (currentHue >= 0) wheel->hue = currentHue;
        if (editing && !writing) {
            wheel->value=color.toQColor();
            wheel->update();
            // A zoom or brush change can arrive while the user is typing.
            // Only an actual foreground change may replace pending hex input.
            if (refreshEntry) entry->setText(color.toQColor().name());
            const QSignalBlocker blocker(erase);
            erase->setChecked(resources()->eraserMode());
        }
    }
    void preview(const KoColor &color) { if(!editing||!editable()||workspace->activeDocument()!=document)return;writing=true;resources()->setFGColor(color);resources()->setEraserMode(false);writing=false;sync(); }
    void stopSample() { if(!sampling)return;sampling=false;if(canvas)canvas->removeEventFilter(q);if(view && view->toolManager()->activeToolId()==QStringLiteral("KritaSelected/KisToolColorSampler"))view->toolManager()->switchToolRequested(tool); }
    SkritaColourPuck *q=nullptr;
};

SkritaColourPuck *SkritaColourPuck::create(SkritaWorkspace *w,KisViewManager *v) {
    if(!w||!v||!w->overlayParent())return nullptr;
    auto *result=new SkritaColourPuck(w,v);
    if(!result->d->registered){delete result;return nullptr;}
    return result;
}
SkritaColourPuck::SkritaColourPuck(SkritaWorkspace *w,KisViewManager *v):QObject(w),d(new Private) {
    d->q=this;d->workspace=w;d->view=v;
    d->puck=new QWidget(w->overlayParent()); SkritaVisual::apply(d->puck);
    d->puck->setMask(QRegion(QRect(2,2,104,104),QRegion::Ellipse) | QRect(84,0,24,24));
    d->puck->setAccessibleName(tr("Foreground colour puck"));
    d->swatch=new ColourFace(d->puck);d->swatch->setGeometry(0,0,108,108);
    d->grip=new PuckGrip(d->puck);d->grip->setGeometry(0,92,108,16);d->grip->setAccessibleName(tr("Move colour puck"));d->grip->setToolTip(tr("Drag the rim to move colour"));d->grip->installEventFilter(this);
    d->panel=new QFrame(w->overlayParent());d->panel->setObjectName(QStringLiteral("skrita_colour_selector"));d->panel->setAccessibleName(tr("Foreground colour selector"));d->panel->setFrameShape(QFrame::StyledPanel);d->panel->setAutoFillBackground(true);SkritaVisual::apply(d->panel);
    auto *outer=new QVBoxLayout(d->panel);outer->setContentsMargins(0,0,0,0);
    auto header = new QHBoxLayout;
    d->panelGrip = new Skrita::PanelGrip(w, d->panel, "colour_editor", tr("Move Colour Editor"));
    header->addWidget(d->panelGrip);
    header->addWidget(new QLabel(tr("Colour Editor"), d->panel), 1);
    auto close = Skrita::closeButton(d->panel, "colour_editor", tr("Close Colour Editor"));
    connect(close, &QToolButton::clicked, this, &SkritaColourPuck::cancel);
    header->addWidget(close);
    outer->addLayout(header);
    auto *scroll=new QScrollArea(d->panel);scroll->setWidgetResizable(true);outer->addWidget(scroll);
    auto *content=new QWidget;SkritaVisual::apply(content);scroll->setWidget(content);
    auto *box=new QVBoxLayout(content);box->addWidget(new QLabel(tr("Foreground colour"),content));d->wheel=new Wheel(d->panel);d->wheel->setObjectName(QStringLiteral("skrita_colour_wheel"));box->addWidget(d->wheel,0,Qt::AlignHCenter);
    auto *swatches=new QHBoxLayout;d->previous=button(tr("Previous"),d->panel);d->current=button(tr("Current"),d->panel);swatches->addWidget(d->previous);swatches->addWidget(d->current);box->addLayout(swatches);
    box->addWidget(new QLabel(tr("Hex colour"),d->panel));
    d->entry=new QLineEdit(d->panel);d->entry->setMinimumHeight(44);d->entry->setAccessibleName(tr("sRGB hexadecimal colour"));box->addWidget(d->entry);
    d->erase=new QCheckBox(tr("Eraser mode (transparent paint)"),d->panel);d->erase->setToolTip(tr("Checked: strokes erase. Unchecked: strokes use the foreground colour. Choosing a colour turns erasing off."));d->erase->setMinimumHeight(44);box->addWidget(d->erase);
    auto *recent=new QHBoxLayout;
    for(int i=0;i<5;++i){auto *b=button(QString::number(i+1),d->panel);b->setToolTip(tr("Recent colour %1").arg(i+1));recent->addWidget(b);connect(b,&QPushButton::clicked,this,[this,i]{auto colors=d->resources()->colorHistoryColors();if(i<colors.size())d->preview(colors[i]);});}
    box->addLayout(recent);
    auto *pick=button(tr("Pick once from canvas"),d->panel);box->addWidget(pick);
    auto *row=new QHBoxLayout;auto *apply=button(tr("Apply"),d->panel);d->apply=apply;auto *discard=button(tr("Cancel"),d->panel);row->addWidget(apply);row->addWidget(discard);box->addLayout(row);d->panel->hide();
    connect(d->swatch,&QPushButton::clicked,this,[this]{if(d->editing)commit();else openSelector();d->sync();});
    connect(d->previous,&QPushButton::clicked,this,[this]{d->preview(d->original);});
    d->wheel->cancelled=[this]{cancel();};
    d->wheel->display=[this](QColor c){KoColor color(c,KoColorSpaceRegistry::instance()->rgb8());if(d->view && d->view->canvasBase())return d->view->canvasBase()->displayRendererInterface()->toQColor(color);return c;};
    d->wheel->changed=[this](QColor c){if(!d->editing || !d->editable())return;KoColor color(c,KoColorSpaceRegistry::instance()->rgb8());color.convertTo(d->view->canvasBase()->displayRendererInterface()->getPaintingColorSpace());d->preview(color);d->entry->setText(c.name());};
    connect(d->entry,&QLineEdit::editingFinished,this,[this]{if(!d->editing || !d->editable())return;const QString text=d->entry->text();QColor c(text);if(text.size()!=7||!text.startsWith('#')||!c.isValid()){d->entry->setToolTip(tr("Enter #RRGGBB in sRGB; the last valid colour is still active."));return;}if(c.name()==d->resources()->fgColor().toQColor().name())return;KoColor color(c,KoColorSpaceRegistry::instance()->rgb8());color.convertTo(d->view->canvasBase()->displayRendererInterface()->getPaintingColorSpace());d->preview(color);});
    connect(d->erase,&QCheckBox::clicked,this,[this](bool on){if(d->editing&&d->editable())d->resources()->setEraserMode(on);});
    connect(discard,&QPushButton::clicked,this,&SkritaColourPuck::cancel);
    connect(apply,&QPushButton::clicked,this,[this]{commit();});
    connect(pick,&QPushButton::clicked,this,[this]{
        if(!d->editable()||!d->view->canvasBase()||d->sampling)return;
        d->canvas=d->view->canvasBase()->canvasWidget();
        d->tool=d->view->toolManager()->activeToolId();d->sampling=true;
        d->panel->hide();d->view->toolManager()->switchToolRequested("KritaSelected/KisToolColorSampler");
    });
    connect(d->entry,&QLineEdit::returnPressed,apply,&QPushButton::click);
    connect(w,&SkritaWorkspace::cancelInteractions,this,&SkritaColourPuck::cancel,Qt::DirectConnection);
    connect(w,&SkritaWorkspace::documentContextChanged,this,[this]{cancel();d->puck->setEnabled(d->editable());d->sync();});
    connect(w,&SkritaWorkspace::workspaceActiveChanged,this,[this](bool){d->puck->setEnabled(d->editable());});
    connect(v->canvasResourceProvider(),&KisCanvasResourceProvider::sigFGColorChanged,this,[this](const KoColor &){d->sync();});
    connect(v->canvasResourceProvider()->resourceManager(),&KoCanvasResourceProvider::canvasResourceChanged,this,[this](int,const QVariant &){d->sync(false);});
    connect(v->nodeManager(),&KisNodeManager::sigNodeActivated,this,[this](KisNodeSP){if(!d->editable())cancel();if(d->puck)d->puck->setEnabled(d->editable());});
    d->registered=w->registerOverlay("colour_puck",d->puck,QRect(252,64,108,108));d->puck->setEnabled(d->editable());d->sync();qApp->installEventFilter(this);
}
SkritaColourPuck::~SkritaColourPuck()
{
    qApp->removeEventFilter(this);
    if (d->grip) d->grip->removeEventFilter(this);
    cancel();
    delete d->panel;
    delete d->puck;
    delete d;
}
void SkritaColourPuck::openSelector(){
    if(!d->panel || !d->puck)return;
    if(d->editing){d->stopSample();d->panel->show();d->panel->raise();return;}if(!d->editable())return;
    connect(d->view->canvasBase()->displayRendererInterface(),&KoColorDisplayRendererInterface::displayConfigurationChanged,this,&SkritaColourPuck::cancel,Qt::UniqueConnection);
    d->document=d->workspace->activeDocument();d->original=d->resources()->fgColor();d->originalErase=d->resources()->eraserMode();d->focus=QApplication::focusWidget();d->editing=true;
    connect(d->document,&QObject::destroyed,this,&SkritaColourPuck::cancel,Qt::UniqueConnection);
    const auto history=d->resources()->colorHistoryColors();
    const auto recentButtons=d->panel->findChildren<QPushButton*>();
    for(auto *b:recentButtons){bool ok=false;int index=b->text().toInt(&ok);if(ok && index>=1 && index<=5){b->setEnabled(index<=history.size());if(index<=history.size())b->setStyleSheet(QString("background:%1").arg(d->view->canvasBase()->displayRendererInterface()->toQColor(history[index-1]).name()));}}
    d->previous->setStyleSheet(QString("background:%1").arg(d->view->canvasBase()->displayRendererInterface()->toQColor(d->original).name()));d->sync();
    d->panel->resize(390,qMin(620,d->workspace->overlayParent()->height()));QRect bounds=d->workspace->overlayParent()->rect();
    d->panel->resize(qMin(390,bounds.width()),qMin(620,bounds.height()));QPoint pos=d->puck->geometry().topRight()+QPoint(8,0);
    d->panelGrip->place(pos);
    d->panel->show();d->panel->raise();d->entry->setFocus();
}
bool SkritaColourPuck::commit(){
    if(!d->editing)return true;
    if(!d->editable() || d->workspace->activeDocument()!=d->document){cancel();return false;}
    const QString text=d->entry->text();
    const QColor c(text);
    if(text.size()!=7 || !text.startsWith('#') || !c.isValid()){
        d->entry->setToolTip(tr("Enter #RRGGBB in sRGB"));d->entry->setFocus();d->entry->selectAll();return false;
    }
    // Commit pending numeric input before the next canvas press creates its snapshot.
    if(c.name()!=d->resources()->fgColor().toQColor().name()){
        KoColor color(c,KoColorSpaceRegistry::instance()->rgb8());
        color.convertTo(d->view->canvasBase()->displayRendererInterface()->getPaintingColorSpace());d->preview(color);
    }
    d->stopSample();
    auto colors=d->resources()->colorHistoryColors();colors.prepend(d->resources()->fgColor());
    while (colors.size() > 20) colors.removeLast();
    d->resources()->setColorHistoryColors(colors);
    d->editing=false;d->panel->hide();d->sync();if(d->document)disconnect(d->document,nullptr,this,nullptr);d->document.clear();
    if(d->focus && d->focus->isVisible())d->focus->setFocus();
    return true;
}
void SkritaColourPuck::cancel(){
    d->endAdjustment(true);
    if(!d->puck || !d->panel || !d->wheel){d->stopSample();d->editing=false;d->moving=false;return;}
    auto *face=static_cast<ColourFace*>(d->swatch.data());
    if(d->moving || d->wheel->down || face->penDown){
        d->consumeRelease=true;
        d->tailTablet=d->moving?d->moveTablet:(d->wheel->down?d->wheel->tablet:true);
        d->tailPointer=d->moving?d->movePointer:(d->wheel->down?d->wheel->pointer:face->pointer);
    }
    face->penDown=false;face->setDown(false);
    d->stopSample();if(d->moving){d->puck->move(d->origin);d->moving=false;if(d->grip && QWidget::mouseGrabber()==d->grip)d->grip->releaseMouse();}
    if (!d->editing) return;
    d->editing = false;
    d->wheel->down = false;
    d->wheel->tablet = false;
    if (QWidget::mouseGrabber() == d->wheel) d->wheel->releaseMouse();
    if(d->document && d->workspace && d->workspace->activeDocument()==d->document && d->resources()){d->resources()->setFGColor(d->original);d->resources()->setEraserMode(d->originalErase);}
    d->panel->hide();d->sync();if(d->focus && d->focus->isVisible())d->focus->setFocus();if(d->document)disconnect(d->document,nullptr,this,nullptr);d->document.clear();
}
bool SkritaColourPuck::eventFilter(QObject *object,QEvent *event){
    auto *target=qobject_cast<QWidget*>(object);
    const bool sameWindow=target && d->puck && target->window()==d->puck->window();
    if (event->type()==QEvent::ApplicationDeactivate){if(d->editing || d->moving || d->adjusting)cancel();return false;}
    if (!sameWindow || !d->wheel)return QObject::eventFilter(object,event);
    if(event->type()==QEvent::WindowDeactivate){cancel();return false;}
    if (event->type() == QEvent::TabletPress && !d->moving && !d->wheel->down)
        d->lastTablet.invalidate();
    if ((object==d->swatch || object==d->wheel || object==d->grip || (d->wheel->down && d->wheel->tablet) || (d->moving && d->moveTablet)) &&
        (event->type()==QEvent::TabletPress || event->type()==QEvent::TabletMove || event->type()==QEvent::TabletRelease))d->lastTablet.restart();
    if ((event->type()==QEvent::MouseButtonPress || event->type()==QEvent::MouseMove || event->type()==QEvent::MouseButtonRelease) &&
        d->lastTablet.isValid() && d->lastTablet.elapsed()<250 && static_cast<QMouseEvent*>(event)->source()!=Qt::MouseEventNotSynthesized){event->accept();return true;}
    if ((d->wheel->down || d->moving) &&
        (event->type()==QEvent::TabletPress || event->type()==QEvent::MouseButtonPress)) {event->accept();return true;}
    if (d->wheel->down && d->wheel->tablet && object!=d->wheel &&
        (event->type()==QEvent::TabletMove || event->type()==QEvent::TabletRelease)){
        auto *t=static_cast<QTabletEvent*>(event);
        if(t->uniqueId()==d->wheel->pointer){
            d->wheel->adjust(d->wheel->mapFromGlobal(t->globalPos()));
            if(event->type()==QEvent::TabletRelease && t->button()==Qt::LeftButton){d->wheel->down=false;d->wheel->tablet=false;}
        }
        event->accept();return true;
    }
    if(d->consumeRelease && (event->type()==QEvent::TabletPress || event->type()==QEvent::MouseButtonPress))d->consumeRelease=false;
    if(d->consumeRelease && event->type()==QEvent::MouseButtonRelease && !d->tailTablet && static_cast<QMouseEvent*>(event)->button()==Qt::LeftButton) {d->consumeRelease=false;event->accept();return true;}
    if(d->consumeRelease && event->type()==QEvent::TabletRelease && d->tailTablet && static_cast<QTabletEvent*>(event)->uniqueId()==d->tailPointer && static_cast<QTabletEvent*>(event)->button()==Qt::LeftButton) {d->consumeRelease=false;event->accept();return true;}
    if(d->sampling && (object==d->canvas || (d->canvas && d->canvas->isAncestorOf(qobject_cast<QWidget*>(object)))) && (event->type()==QEvent::MouseButtonRelease||event->type()==QEvent::TabletRelease)) {
        // Let the native sampler finish its stroke before restoring its predecessor.
        QTimer::singleShot(0,this,[this]{if(!d->sampling)return;d->stopSample();if(d->editing){d->sync();d->panel->show();d->panel->raise();}});
    }
    if(d->editing && event->type()==QEvent::ShortcutOverride) {
        auto *widget=qobject_cast<QWidget*>(object);
        if(widget && (widget==d->panel || d->panel->isAncestorOf(widget))) {event->accept();return true;}
    }
    if(event->type()==QEvent::KeyPress && (d->editing||d->moving)) {auto *key=static_cast<QKeyEvent*>(event);if(key->key()==Qt::Key_Escape){cancel();return true;}if(d->editing && !d->sampling && (key->key()==Qt::Key_Return||key->key()==Qt::Key_Enter) && object!=d->entry){d->apply->click();return true;}}
    if(d->editing && !d->sampling && (event->type()==QEvent::MouseButtonPress||event->type()==QEvent::TabletPress)){
        auto *widget=qobject_cast<QWidget*>(object);
        // Inspecting Window visibility must not commit a colour preview.
        if (widget && widget->objectName() == QStringLiteral("skrita_window_button")) return false;
        if(widget && widget!=d->panel && !d->panel->isAncestorOf(widget) && widget!=d->puck && !d->puck->isAncestorOf(widget)){
            if(!commit()){
                d->consumeRelease=true;d->tailTablet=event->type()==QEvent::TabletPress;
                d->tailPointer=d->tailTablet?static_cast<QTabletEvent*>(event)->uniqueId():0;
                event->accept();return true;
            }
            // Continue the original press: the native brush now reads the chosen foreground.
            return false;
        }
    }
    const bool pointerEvent=event->type()==QEvent::TabletPress || event->type()==QEvent::TabletMove || event->type()==QEvent::TabletRelease ||
        event->type()==QEvent::MouseButtonPress || event->type()==QEvent::MouseMove || event->type()==QEvent::MouseButtonRelease;
    if (d->adjusting && ((object==d->swatch && (event->type()==QEvent::Hide || event->type()==QEvent::UngrabMouse))
        || (event->type()==QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape))) {
        d->endAdjustment(true);
        return event->type()==QEvent::KeyPress;
    }
    if (pointerEvent && !d->editing && (object==d->swatch || d->adjusting)) {
        const bool pen=event->type()==QEvent::TabletPress || event->type()==QEvent::TabletMove || event->type()==QEvent::TabletRelease;
        const bool press=event->type()==QEvent::TabletPress || event->type()==QEvent::MouseButtonPress;
        const bool release=event->type()==QEvent::TabletRelease || event->type()==QEvent::MouseButtonRelease;
        auto *t=pen?static_cast<QTabletEvent*>(event):nullptr;
        auto *m=pen?nullptr:static_cast<QMouseEvent*>(event);
        const QPoint point=pen?t->globalPos():m->globalPos();
        if (press && !d->adjusting && (pen?t->button():m->button())==Qt::LeftButton &&
            (pen?t->buttons():m->buttons())==Qt::LeftButton && d->editable()) {
            d->adjusting=true;
            d->adjustPen=pen;
            d->adjustId=pen?t->uniqueId():0;
            d->axis=0;
            d->startPoint=point;
            d->startColour=d->resources()->fgColor();
            d->adjustErase=d->resources()->eraserMode();
            d->adjustDoc=d->workspace->activeDocument();
            d->swatch->setDown(true);
            if (!pen) d->swatch->grabMouse();
        }
        if (!d->adjusting) return false;
        event->accept();
        if (pen!=d->adjustPen || (pen && t->uniqueId()!=d->adjustId)) return true;
        if (!d->editable() || d->workspace->activeDocument()!=d->adjustDoc) {
            d->endAdjustment(true);
            return true;
        }
        const QPoint delta=point-d->startPoint;
        if (!d->axis && qMax(qAbs(delta.x()),qAbs(delta.y()))>=8)
            d->axis=qAbs(delta.x())>qAbs(delta.y())?1:2;
        if (d->axis) {
            const QColor base=d->startColour.toQColor();
            const double saturation=qBound(0.,base.hslSaturationF()+(d->axis==1?delta.x()/150.:0.),1.);
            const double light=qBound(0.,base.lightnessF()-(d->axis==2?delta.y()/150.:0.),1.);
            const double hue=base.hslHue()<0?d->wheel->hue/360.:base.hslHueF();
            KoColor c(QColor::fromHslF(hue,saturation,light,base.alphaF()),KoColorSpaceRegistry::instance()->rgb8());
            c.convertTo(d->startColour.colorSpace());
            d->resources()->setFGColor(c);
            d->resources()->setEraserMode(false);
        }
        if (release && (pen?t->button():m->button())==Qt::LeftButton) {
            const bool tap=!d->axis;
            d->endAdjustment(false);
            if (tap) d->swatch->click();
        }
        return true;
    }
    if(pointerEvent && (object==d->grip || d->moving)){
        const bool tablet=event->type()==QEvent::TabletPress || event->type()==QEvent::TabletMove || event->type()==QEvent::TabletRelease;
        const bool press=event->type()==QEvent::TabletPress || event->type()==QEvent::MouseButtonPress;
        const bool release=event->type()==QEvent::TabletRelease || event->type()==QEvent::MouseButtonRelease;
        const auto pos=tablet?static_cast<QTabletEvent*>(event)->globalPos():static_cast<QMouseEvent*>(event)->globalPos();
        const auto button=tablet?static_cast<QTabletEvent*>(event)->button():static_cast<QMouseEvent*>(event)->button();
        const auto buttons=tablet?static_cast<QTabletEvent*>(event)->buttons():static_cast<QMouseEvent*>(event)->buttons();
        if(press){
            if(d->moving || button!=Qt::LeftButton || (buttons & ~Qt::LeftButton)){event->accept();return true;}
            d->moveTablet=tablet;d->movePointer=tablet?static_cast<QTabletEvent*>(event)->uniqueId():0;
            d->origin=d->puck->pos();d->press=pos;d->moving=true;
            if(!tablet){d->grip->grabMouse();if(QWidget::mouseGrabber()!=d->grip)cancel();}
        } else if(d->moving){
            if(tablet!=d->moveTablet || (tablet && static_cast<QTabletEvent*>(event)->uniqueId()!=d->movePointer)){event->accept();return true;}
            QPoint p=d->origin+pos-d->press;QSize bounds=d->puck->parentWidget()->size()-d->puck->size();
            d->puck->move(qBound(0,p.x(),qMax(0,bounds.width())),qBound(0,p.y(),qMax(0,bounds.height())));
            if(release && button==Qt::LeftButton){d->moving=false;if(QWidget::mouseGrabber()==d->grip)d->grip->releaseMouse();d->workspace->saveOverlay("colour_puck");}
        }
        event->accept();return true;
    }
    if(object==d->grip && event->type()==QEvent::UngrabMouse && d->moving)cancel();
    return QObject::eventFilter(object,event);
}
