// SPDX-License-Identifier: GPL-2.0-or-later
#include "Lagoon.h"
#include "../brushes/PaletteStyle.h"
#include <QRegion>
#include "Gesture.h"
#include "../SkritaWorkspace.h"
#include <KisViewManager.h>
#include <kactioncollection.h>
#include <KisDocument.h>
#include <kis_canvas2.h>
#include <kis_canvas_controller.h>
#include <kis_coordinates_converter.h>
#include <QAction>
#include <QElapsedTimer>
#include <utility>
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QTabletEvent>
#include <QPainter>
#include <QPointer>
#include <QWidget>
#include <array>

namespace {
class Lagoon final : public QWidget {
public:
    Lagoon(SkritaWorkspace *workspace, KisViewManager *view, SkritaLagoonHooks hooks)
        : QWidget(workspace->overlayParent()), ws(workspace), vm(view), hooks(std::move(hooks)) {
        setFocusPolicy(Qt::StrongFocus);
        setAccessibleName(tr("Lagoon: canvas commands"));
        setToolTip(tr("Press and drag to a command; click to pin. Escape cancels."));
        setAttribute(Qt::WA_NoMousePropagation);
        setAttribute(Qt::WA_AcceptTouchEvents, false); // Native touch navigation remains untouched.
        qApp->installEventFilter(this);
        connect(ws, &SkritaWorkspace::cancelInteractions, this, [this] { cancel(); });
        connect(ws, &SkritaWorkspace::documentContextChanged, this, [this] {
            cancel();
            if (document) disconnect(document, nullptr, this, nullptr);
            document = ws->activeDocument();
            if (document) connect(document, &QObject::destroyed, this, [this] { cancel(); });
            update();
        });
        connect(ws, &SkritaWorkspace::workspaceActiveChanged, this, [this](bool active) {
            cancel(); setVisible(active); place();
        });
        connect(ws, &SkritaWorkspace::layoutReset, this, [this] { cancel(); place(); });
        document = ws->activeDocument();
        if (document) connect(document, &QObject::destroyed, this, [this] { cancel(); });
        place();
    }
    ~Lagoon() override { cancel(); qApp->removeEventFilter(this); }
private:
    enum Mode { Closed, Fan, Navigation } mode = Closed;
    QPointer<SkritaWorkspace> ws;
    QPointer<KisViewManager> vm;
    QPointer<KisDocument> document;
    QPointer<QWidget> oldFocus;
    SkritaLagoonHooks hooks;
    bool pinned = false, down = false, pen = false, tombstone = false, tombstonePen = false;
    bool releasing = false;
    QElapsedTimer lastTablet;
    qint64 pointer = 0, deadPointer = 0;
    int selected = -1, drag = -1;
    QPointF start, last;
    double maxDistance = 0, startZoom = 1, startRotation = 0;
    KoZoomMode::Mode startZoomMode = KoZoomMode::ZOOM_CONSTANT;
    QPointF startCenter;
    QPointer<KisCanvasController> dragController;
    const std::array<QString, 6> labels = {{tr("Favourites"), tr("Layers"), tr("Colour"), tr("Brush controls"), tr("Undo"), tr("Navigate")}};
    KisCanvasController *controller() const {
        return vm && vm->canvasBase() ? dynamic_cast<KisCanvasController *>(vm->canvasBase()->canvasController()) : nullptr;
    }
    QAction *undo() const {
        return vm && vm->actionCollection() ? vm->actionCollection()->action(QStringLiteral("edit_undo")) : nullptr;
    }
    bool enabled(int i) const {
        if (!ws || !ws->isActive()) return false;
        switch (i) {
        case 0: return bool(hooks.favourites);
        case 1: return bool(hooks.layers);
        case 2: return document && bool(hooks.colour);
        case 3: return document && bool(hooks.brushControls);
        case 4: return undo() && undo()->isEnabled();
        case 5: return document && controller();
        default: return false;
        }
    }
    QPointF origin() const { return QPointF(36, height() - 36); }
    bool rows() const { return width() < 420 || height() < 340; }
    QRect row(int i) const { return QRect(8, height() - 72 - (6-i)*44, 180, 44); }
    QRect nav(int i) const { return QRect(8, height() - 72 - (4-i)*44, 180, 44); }
    QRect label(int i) const {
        // Nonoverlapping 44-DIP labels; their full rectangles are selectable.
        static const int x[] = {210, 210, 158, 106, 54, 8};
        static const int y[] = {44, 90, 136, 182, 228, 274};
        return QRect(x[i], height() - y[i] - 22, 148, 44);
    }
    int hit(QPointF p) const {
        for (int i = 0; i < 6; ++i)
            if ((rows() ? row(i) : label(i)).contains(p.toPoint())) return i;
        if (rows()) return -1;
        const auto d = p - origin(); return SkritaLagoon::sector(d.x(), d.y());
    }
    void place() {
        if (!parentWidget()) return;
        if (mode == Closed) {
            setGeometry(0, std::max(0, parentWidget()->height()-232),232,232);
            const QPoint c=origin().toPoint();
            QRegion ring(QRect(c.x()-190,c.y()-190,380,380),QRegion::Ellipse);
            ring-=QRegion(QRect(c.x()-120,c.y()-120,240,240),QRegion::Ellipse);
            ring&=QRegion(QRect(c.x(),0,width()-c.x(),c.y()+1));
            ring|=QRegion(QRect(c.x()-26,c.y()-26,52,52),QRegion::Ellipse);
            setMask(ring);
        } else { clearMask();setGeometry(parentWidget()->rect()); }
        update();
    }
    void open(Mode next) {
        if (mode == Closed) oldFocus = QApplication::focusWidget();
        mode = next; selected = -1; place(); raise(); setFocus(Qt::OtherFocusReason);
    }
    void finish() {
        mode = Closed; pinned = false; selected = -1; place();
        if (oldFocus && oldFocus->isVisible()) oldFocus->setFocus(Qt::OtherFocusReason);
        oldFocus.clear();
    }
    void releaseCapture() {
        releasing = true;
        if (QWidget::mouseGrabber() == this) releaseMouse();
        releasing = false;
    }
    void restore() {
        if (dragController) {
            dragController->rotateCanvas(startRotation - dragController->rotation());
            dragController->setZoom(startZoomMode, startZoom);
            dragController->setPreferredCenter(startCenter);
        }
    }
    void cancel() {
        if (down) { tombstone = true; tombstonePen = pen; deadPointer = pointer; }
        if (drag >= 0) restore();
        drag = -1; dragController.clear(); down = false;
        releaseCapture(); finish();
    }
    void dispatch(int i) {
        if (!enabled(i)) { finish(); return; }
        if (i == 5) { open(Navigation); return; }
        finish();
        switch(i) {
        case 0: hooks.favourites(); break;
        case 1: hooks.layers(); break;
        case 2: hooks.colour(); break;
        case 3: hooks.brushControls(); break;
        case 4: if (undo() && undo()->isEnabled()) undo()->trigger(); break;
        }
    }
    void press(QPointF p, bool tablet, qint64 id) {
        if (down || !ws || !ws->isActive()) return;
        tombstone = false; down = true; pen = tablet; pointer = id;
        start = last = mapToParent(p.toPoint()); maxDistance = 0;
        if (mode == Closed) { open(Fan); pinned = false; }
        else if (mode == Navigation) {
            for (int i = 0; i < 4; ++i) if (nav(i).contains(p.toPoint())) drag = i;
            if (drag >= 0 && controller() && document) {
                dragController = controller();
                startZoom = vm->canvasBase()->coordinatesConverter()->zoom();
                startZoomMode = vm->canvasBase()->coordinatesConverter()->zoomMode();
                startRotation = dragController->rotation(); startCenter = dragController->preferredCenter();
            } else drag = -1;
        }
        // Qt routes tablet sequences to their press target; grab mouse for mouse sequences.
        if (!pen) {
            grabMouse();
            if (QWidget::mouseGrabber() != this) { cancel(); return; }
        }
        update();
    }
    void move(QPointF parentPos) {
        maxDistance = std::max(maxDistance, std::hypot(parentPos.x()-start.x(), parentPos.y()-start.y()));
        if (mode == Fan) selected = hit(mapFromParent(parentPos.toPoint()));
        if (mode == Navigation && dragController) {
            const auto delta = parentPos - start;
            if (drag == 0) dragController->setPreferredCenter(startCenter - delta);
            if (drag == 1) dragController->setZoom(KoZoomMode::ZOOM_CONSTANT, SkritaLagoon::zoom(startZoom, delta.y()));
            if (drag == 2) dragController->rotateCanvas(SkritaLagoon::rotation(startRotation, delta.x()) - dragController->rotation());
        }
        last = parentPos; update();
    }
    void release(QPointF p) {
        move(p); down = false; releaseCapture();
        if (mode == Navigation) {
            if (drag == 3 && dragController && nav(3).contains(mapFromParent(p.toPoint()))) {
                dragController->resetCanvasRotation(); dragController->setZoom(KoZoomMode::ZOOM_PAGE, 0);
            }
            const bool outside = drag < 0;
            drag = -1; dragController.clear();
            if (outside) finish();
            return;
        }
        const auto d = mapFromParent(p.toPoint()) - origin();
        if (!pinned && std::hypot(d.x(), d.y()) < 40 && SkritaLagoon::pin(maxDistance)) {
            pinned = true; update(); return;
        }
        dispatch(selected);
    }
    bool eventFilter(QObject *watched, QEvent *e) override {
        if (watched == parentWidget() && e->type() == QEvent::Resize) { cancel(); place(); }
        if (e->type() == QEvent::ApplicationDeactivate ||
            (watched == window() && (e->type() == QEvent::WindowDeactivate || e->type() == QEvent::ScreenChangeInternal))) cancel();
        auto *receiver = qobject_cast<QWidget *>(watched);
        const bool sameWindow = receiver && receiver->window() == window();
        if (!sameWindow) return QWidget::eventFilter(watched, e);
        if (down && watched != this &&
            (e->type() == QEvent::TabletMove || e->type() == QEvent::TabletRelease)) {
            auto *t = static_cast<QTabletEvent *>(e);
            if (pen && t->uniqueId() == pointer) {
                lastTablet.restart();
                const QPointF p = parentWidget()->mapFromGlobal(t->globalPos());
                if (e->type() == QEvent::TabletRelease && t->button() == Qt::LeftButton) release(p);
                else if (e->type() == QEvent::TabletMove) move(p);
            }
            e->accept(); return true;
        }
        if (e->type() == QEvent::MouseButtonRelease && tombstone && !tombstonePen) {
            auto *m = static_cast<QMouseEvent *>(e);
            if (m->button() == Qt::LeftButton) { tombstone = false; e->accept(); return true; }
        }
        if (e->type() == QEvent::TabletRelease && tombstone && tombstonePen) {
            auto *t = static_cast<QTabletEvent *>(e);
            if (t->uniqueId() == deadPointer) { tombstone = false; e->accept(); return true; }
        }
        if (((down && pen) || (lastTablet.isValid() && lastTablet.elapsed() < 150)) && (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonRelease || e->type() == QEvent::MouseMove)) {
            auto *m = static_cast<QMouseEvent *>(e);
            if ((down && pen) || m->source() != Qt::MouseEventNotSynthesized) { e->accept(); return true; }
        }
        return QWidget::eventFilter(watched, e);
    }
    bool event(QEvent *e) override {
        if (e->type() == QEvent::UngrabMouse && down && !releasing) cancel();
        if (e->type() == QEvent::Hide && mode != Closed) cancel();
        if (e->type() == QEvent::TabletPress || e->type() == QEvent::TabletMove || e->type() == QEvent::TabletRelease) {
            auto *t = static_cast<QTabletEvent *>(e);
            lastTablet.restart();
            if (e->type() == QEvent::TabletPress && t->button() == Qt::LeftButton) press(t->posF(), true, t->uniqueId());
            else if (down && pen && pointer == t->uniqueId()) {
                QPointF p = mapToParent(t->pos());
                if (e->type() == QEvent::TabletRelease && t->button() == Qt::LeftButton) release(p);
                else if (e->type() == QEvent::TabletMove) move(p);
            }
            e->accept(); return true;
        }
        return QWidget::event(e);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton && !down) press(e->localPos(), false, 0);
        e->accept();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (down && !pen) move(mapToParent(e->pos()));
        e->accept();
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (down && !pen && e->button() == Qt::LeftButton) release(mapToParent(e->pos()));
        e->accept();
    }
    void keyPressEvent(QKeyEvent *e) override {
        if (e->key() == Qt::Key_Escape) { cancel(); e->accept(); return; }
        if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Space) {
            if (mode == Closed) { open(Fan); pinned = true; }
            else if (mode == Fan && !down) dispatch(selected);
            e->accept(); return;
        }
        if (mode == Fan && !down && (e->key() == Qt::Key_Left || e->key() == Qt::Key_Up || e->key() == Qt::Key_Right || e->key() == Qt::Key_Down)) {
            const int step = (e->key() == Qt::Key_Left || e->key() == Qt::Key_Up) ? -1 : 1;
            for (int n = 0; n < 6; ++n) { selected = (selected + step + 6) % 6; if (enabled(selected)) break; }
            update(); e->accept(); return;
        }
        QWidget::keyPressEvent(e);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
        QFont f = font(); f.setPixelSize(std::max(12, f.pixelSize())); p.setFont(f);
        if (mode == Closed) {
            const auto o=origin();
            QPainterPath arc;arc.moveTo(o+QPointF(120,0));arc.lineTo(o+QPointF(190,0));
            arc.arcTo(QRectF(o.x()-190,o.y()-190,380,380),0,90);
            arc.lineTo(o+QPointF(0,-120));arc.arcTo(QRectF(o.x()-120,o.y()-120,240,240),90,-90);arc.closeSubpath();
            p.setPen(QColor("#b3b7b7"));p.setBrush(QColor("#efefee"));p.drawPath(arc);
            const SkritaVisual::Symbol symbols[]={SkritaVisual::Brush,SkritaVisual::Layers,SkritaVisual::Colour,SkritaVisual::Controls,SkritaVisual::Undo,SkritaVisual::Navigate};
            for(int i=0;i<6;++i) {
                const double a=(i*15+7.5)*std::acos(-1.0)/180;
                const QPointF c=o+QPointF(156*std::cos(a),-156*std::sin(a));
                SkritaVisual::draw(p,symbols[i],QRectF(c.x()-12,c.y()-12,24,24),enabled(i)?QColor("#585b5d"):QColor("#a5aaaa"));
            }
            SkritaVisual::puck(p,QRectF(o.x()-25,o.y()-25,50,50),hasFocus());
            SkritaVisual::draw(p,SkritaVisual::More,QRectF(o.x()-12,o.y()-12,24,24));
            return;
        }
        auto button = [&](QRect r, QString text, bool active, bool available) {
            p.setBrush(active ? QColor("#d3e3ed") : QColor("#efefee"));
            p.setPen(active ? QColor("#7894a7") : QColor("#b4b7b7")); p.drawRoundedRect(r.adjusted(1,1,-1,-1), 5, 5);
            p.setPen(available ? QColor("#45484a") : QColor("#a0a5a5"));
            p.drawText(r.adjusted(38,0,-4,0), Qt::AlignVCenter | Qt::AlignLeft, text);
        };
        if (mode == Navigation) {
            const QString names[] = {tr("Pan"), tr("Zoom"), tr("Rotate"), tr("Reset View")};
            for (int i = 0; i < 4; ++i) { button(nav(i), names[i], drag == i, controller() && document);SkritaVisual::draw(p,SkritaVisual::Navigate,QRectF(nav(i).x()+9,nav(i).y()+10,24,24)); }
        } else {
            if (!rows()) {
                p.setBrush(QColor(239,239,238,235)); p.setPen(QColor("#b4b7b7"));
                const auto o = origin(); p.drawPie(QRectF(o.x()-196,o.y()-196,392,392), 0,90*16);
                for (int i = 0; i < 6; ++i) {
                    const double a = (i * 15 + 7.5) * std::acos(-1.0)/180;
                    p.drawLine(o + QPointF(40*std::cos(a),-40*std::sin(a)), label(i).center());
                }
            }
            const SkritaVisual::Symbol icons[]={SkritaVisual::Brush,SkritaVisual::Layers,SkritaVisual::Colour,SkritaVisual::Controls,SkritaVisual::Undo,SkritaVisual::Navigate};
            for(int i=0;i<6;++i) {
                const QRect r=rows()?row(i):label(i);button(r,labels[i],selected==i,enabled(i));
                SkritaVisual::draw(p,icons[i],QRectF(r.x()+8,r.y()+10,24,24),enabled(i)?QColor("#585b5d"):QColor("#a5aaaa"));
            }
        }
        p.setPen(QColor("#62696b")); p.drawText(QRect(8,height()-62,210,54), Qt::AlignVCenter, tr("Escape to cancel"));
    }
};
}
QWidget *registerSkritaLagoon(SkritaWorkspace *workspace, KisViewManager *view, SkritaLagoonHooks hooks) {
    if (!workspace || !workspace->overlayParent() || !view) return nullptr;
    auto *lagoon = new Lagoon(workspace, view, std::move(hooks));
    if (!workspace->registerOverlay(QStringLiteral("lagoon"), lagoon,
            QRect(0, std::max(0, workspace->overlayParent()->height()-232),232,232))) {
        delete lagoon; return nullptr;
    }
    return lagoon;
}
