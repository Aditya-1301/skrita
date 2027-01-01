// SPDX-License-Identifier: GPL-2.0-or-later
#include "BrushPuck.h"
#include "../brushes/PaletteStyle.h"
#include "Gesture.h"
#include "../SkritaWorkspace.h"
#include <KisViewManager.h>
#include <KisDocument.h>
#include <kis_canvas_resource_provider.h>
#include <kis_node.h>
#include <kis_image_config.h>
#include <KoCanvasResourceProvider.h>
#include <QApplication>
#include <QAction>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QRegion>
#include <QPushButton>
#include <QTabletEvent>
#include <QTimer>
#include <QVBoxLayout>

namespace {
class BrushPuck final : public QWidget {
public:
    BrushPuck(SkritaWorkspace *workspace, KisViewManager *view)
        : QWidget(workspace->overlayParent()), ws(workspace), vm(view) {
        SkritaVisual::apply(this);
        setFocusPolicy(Qt::StrongFocus);
        setAccessibleName(tr("Brush size and opacity puck"));
        setToolTip(tr("Brush size / opacity: drag left or right to change size; up or down to change opacity. Click or press Space for numeric values. The blue rim means controls are open. Drag the small bar below Opacity to move the puck."));
        setAccessibleDescription(tr("Circular brush size and opacity control. Horizontal drag changes size, vertical drag changes opacity. Click opens numeric controls."));
        setAttribute(Qt::WA_AcceptTouchEvents, false);
        qApp->installEventFilter(this);
        connect(ws, &SkritaWorkspace::cancelInteractions, this, [this] { cancel(); }, Qt::DirectConnection);
        connect(ws, &SkritaWorkspace::documentContextChanged, this, [this] { bindDocument(); });
        connect(ws, &SkritaWorkspace::workspaceActiveChanged, this, [this](bool) { update(); });
        auto *r = resources();
        if (r && r->resourceManager()) connect(r->resourceManager(), &KoCanvasResourceProvider::canvasResourceChanged, this, [this](int, const QVariant &) { update(); });
        bindDocument();
    }
    ~BrushPuck() override { cancel(); qApp->removeEventFilter(this); }
private:
    KisCanvasResourceProvider *resources() const { return vm ? vm->canvasResourceProvider() : nullptr; }
    bool editable() const {
        return ws && ws->isActive() && document && document->isReadWrite() && vm && vm->activeNode() && vm->activeNode()->hasEditablePaintDevice() && resources();
    }
    void bindDocument() {
        cancel();
        disconnect(destroyConnection);
        document = ws->activeDocument();
        if (document) destroyConnection = connect(document, &QObject::destroyed, this, [this] { cancel(); document = nullptr; update(); });
        update();
    }
    void restoreFocus() { if (previousFocus && previousFocus->isVisible()) previousFocus->setFocus(Qt::OtherFocusReason); previousFocus = nullptr; }
    void values(double size, double opacity) { if (resources()) { resources()->setSize(size); resources()->setOpacity(opacity / 100.0); } update(); }
    void cancel() {
        if (pressed) { cancelledTail = true; pressed = false; if (!moving) values(startSize, startOpacity); else move(startPosition); releaseOwned(); restoreFocus(); }
        if (editor) { editor->hide(); editor->deleteLater(); editor = nullptr; restoreFocus(); }
        update();
    }
    void releaseOwned() { if (QWidget::mouseGrabber() == this) releaseMouse(); }
    bool begin(QPointF global, bool pen, qint64 id, bool grip) {
        if (pressed || cancelledTail || editor || !editable()) return false;
        previousFocus = QApplication::focusWidget();
        maxSize = KisImageConfig(true).maxBrushSize();
        startSize = resources()->size(); startOpacity = resources()->opacity() * 100;
        origin = global; startPosition = pos(); moving = grip; axis = SkritaBrush::Axis::None;
        tablet = pen; pointer = id; pressed = true;
        if (!pen) {
            grabMouse();
            if (QWidget::mouseGrabber() != this) { cancel(); return false; }
        }
        setFocus(Qt::OtherFocusReason); update(); return true;
    }
    void drag(QPointF global) {
        if (!pressed) return;
        if (!editable()) { cancel(); return; }
        QPointF d = global - origin;
        if (moving) {
            QPoint p = startPosition + d.toPoint();
            p.setX(qBound(0, p.x(), qMax(0, parentWidget()->width() - width())));
            p.setY(qBound(0, p.y(), qMax(0, parentWidget()->height() - height()))); move(p);
        } else {
            if (axis == SkritaBrush::Axis::None) axis = SkritaBrush::axis(d.x(), d.y());
            if (axis == SkritaBrush::Axis::Size) values(SkritaBrush::size(startSize, d.x(), maxSize), startOpacity);
            if (axis == SkritaBrush::Axis::Opacity) values(startSize, SkritaBrush::opacity(startOpacity, d.y()));
        }
        update();
    }
    void finish() {
        if (!pressed) return;
        bool click = !moving && axis == SkritaBrush::Axis::None;
        pressed = false; releaseOwned();
        if (moving) ws->saveOverlay(QStringLiteral("brush_puck"));
        if (click) openEditor(); else restoreFocus();
        update();
    }
    void openEditor() {
        if (editor || !editable()) return;
        if (!previousFocus) previousFocus = QApplication::focusWidget();
        auto *panel = new QWidget(parentWidget()); editor = panel;
        SkritaVisual::apply(panel); panel->setAutoFillBackground(true); panel->setAccessibleName(tr("Brush numeric controls"));
        auto *layout = new QFormLayout(panel);
        auto *size = new QDoubleSpinBox(panel); size->setRange(0.01, KisImageConfig(true).maxBrushSize()); size->setSuffix(tr(" px")); size->setValue(resources()->size()); size->setAccessibleName(tr("Size in document pixels"));
        auto *opacity = new QDoubleSpinBox(panel); opacity->setRange(0, 100); opacity->setSuffix(tr(" %")); opacity->setValue(resources()->opacity()*100); opacity->setAccessibleName(tr("Opacity percent"));
        size->setMinimumHeight(44); opacity->setMinimumHeight(44);
        layout->addRow(tr("Size"), size); layout->addRow(tr("Opacity"), opacity);
        auto *apply = new QPushButton(tr("Apply"), panel); auto *discard = new QPushButton(tr("Cancel"), panel);
        apply->setMinimumHeight(44); discard->setMinimumHeight(44); layout->addRow(apply, discard);
        auto commit = [this, size, opacity] { if (editable()) values(size->value(), opacity->value()); cancel(); };
        connect(apply, &QPushButton::clicked, this, commit);
        connect(discard, &QPushButton::clicked, this, [this] { cancel(); });
        panel->adjustSize(); panel->move(qBound(0, x(), qMax(0,parentWidget()->width()-panel->width())), qBound(0,y()+height(),qMax(0,parentWidget()->height()-panel->height())));
        panel->show(); panel->raise(); size->setFocus(); size->selectAll();
    }
    bool eventFilter(QObject *object, QEvent *event) override {
        const auto type = event->type();
        // Qt clears its tablet target during window-to-widget dispatch.
        if (!object->isWidgetType() && (type == QEvent::TabletPress ||
            type == QEvent::TabletMove || type == QEvent::TabletRelease)) return false;
        if (cancelledTail && (type == QEvent::TabletPress ||
            (type == QEvent::MouseButtonPress && static_cast<QMouseEvent *>(event)->source() == Qt::MouseEventNotSynthesized))) cancelledTail = false;
        if ((pressed || editor) && (type == QEvent::ApplicationDeactivate || type == QEvent::WindowDeactivate || type == QEvent::TouchCancel)) cancel();
        if (object == this && ((type == QEvent::UngrabMouse && pressed) || type == QEvent::Hide)) cancel();
        if ((pressed || editor) && type == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() == Qt::Key_Escape) { cancel(); return true; }
            if (editor && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
                const auto boxes = editor->findChildren<QDoubleSpinBox *>();
                for (auto *box : boxes) box->interpretText();
                if (editable() && boxes.size() == 2) {
                    values(boxes[0]->value(), boxes[1]->value());
                }
                cancel();
                return true;
            }
            // Keep painting shortcuts away from the canvas while editing/captured.
            if (pressed) return true;
        }
        if (editor && type == QEvent::ShortcutOverride) { event->accept(); return true; }
        if (editor && (type == QEvent::MouseButtonPress || type == QEvent::TabletPress)) {
            auto *target = qobject_cast<QWidget *>(object);
            if (target && target != editor && !editor->isAncestorOf(target)) {
                tablet = type == QEvent::TabletPress;
                if (tablet) pointer = static_cast<QTabletEvent *>(event)->uniqueId();
                cancel(); cancelledTail = true; return true;
            }
        }
        if (type == QEvent::TabletPress || type == QEvent::TabletMove || type == QEvent::TabletRelease) {
            auto *e = static_cast<QTabletEvent *>(event);
            if (pressed || cancelledTail) {
                if (!tablet || e->uniqueId() != pointer) return true;
                if (type == QEvent::TabletRelease) { if (pressed) { drag(e->globalPosF()); finish(); } cancelledTail = false; suppressMouse = true; QTimer::singleShot(250, this, [this] { if (!pressed) suppressMouse = false; }); }
                else if (pressed) drag(e->globalPosF());
                e->accept(); return true;
            }
            if (object == this && type == QEvent::TabletPress && e->button() == Qt::LeftButton && !(e->buttons() & ~Qt::LeftButton)) {
                suppressMouse = true; begin(e->globalPosF(), true, e->uniqueId(), e->posF().y() >= 92); e->accept(); return true;
            }
        }
        if (type == QEvent::MouseButtonPress || type == QEvent::MouseMove || type == QEvent::MouseButtonRelease) {
            auto *e = static_cast<QMouseEvent *>(event);
            if (e->source() != Qt::MouseEventNotSynthesized && suppressMouse && (pressed || cancelledTail)) { e->accept(); return true; }
            if (pressed || cancelledTail) {
                if (tablet) return true;
                if (type == QEvent::MouseButtonRelease && e->button() == Qt::LeftButton) { if (pressed) { drag(e->screenPos()); finish(); } cancelledTail = false; }
                else if (pressed && type == QEvent::MouseMove) drag(e->screenPos());
                e->accept(); return true;
            }
            if (object == this && type == QEvent::MouseButtonPress && e->source() == Qt::MouseEventNotSynthesized) {
                suppressMouse = false;
                if (e->button() == Qt::LeftButton && e->buttons() == Qt::LeftButton) begin(e->screenPos(), false, 0, e->localPos().y() >= 92);
                return true;
            }
        }
        return QWidget::eventFilter(object, event);
    }
    bool event(QEvent *event) override {
        if (event->type() == QEvent::Resize) setMask(QRegion(rect().adjusted(2,2,-2,-2),QRegion::Ellipse) | QRect(84,0,24,24));
        if (event->type() == QEvent::Show || event->type() == QEvent::Hide) {
            if (auto *toggle=findChild<QAction *>(QStringLiteral("skrita_toggle_brush_puck"))) toggle->setChecked(!isHidden());
        }
        // Let every application filter see an unowned tail before consuming it
        // locally. Another overlay may own it regardless of filter install order.
        switch (event->type()) {
        case QEvent::TabletPress:
        case QEvent::TabletMove:
        case QEvent::TabletRelease:
        case QEvent::MouseButtonPress:
        case QEvent::MouseMove:
        case QEvent::MouseButtonRelease:
            event->accept(); return true;
        default:
            return QWidget::event(event);
        }
    }
    void keyPressEvent(QKeyEvent *e) override {
        if (e->key() == Qt::Key_Space || e->key() == Qt::Key_Return) { openEditor(); e->accept(); } else QWidget::keyPressEvent(e);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
        SkritaVisual::puck(p,QRectF(2,2,102,102),hasFocus() || editor || pressed);
        if (editor) {p.setPen(QPen(QColor("#54788e"),3));p.setBrush(Qt::NoBrush);p.drawEllipse(QRectF(5,5,96,96));}
        QLinearGradient inset(14,14,88,88); inset.setColorAt(0,QColor("#d9dbda")); inset.setColorAt(1,QColor("#f0f0ef"));
        p.setPen(QPen(QColor("#a9adad"),1));p.setBrush(inset);p.drawEllipse(QRectF(13,13,80,80));
        const double size=resources()?resources()->size():8;
        const double radius=qBound(2.0,std::sqrt(size)*1.3,8.0);
        QFont labelFont=font();labelFont.setPixelSize(11);labelFont.setBold(true);p.setFont(labelFont);
        const bool opacityDrag = pressed && !moving && axis == SkritaBrush::Axis::Opacity;
        const bool sizeDrag = pressed && !moving && axis == SkritaBrush::Axis::Size;
        const QColor ink("#45484a"), active("#0668b6");
        p.setPen(sizeDrag ? active : ink);
        p.drawText(QRect(15,12,76,16),Qt::AlignCenter,tr("↔ Size"));
        p.setPen(Qt::NoPen);p.setBrush(QColor(65,68,69,editable()?qRound(55+resources()->opacity()*170):70));p.drawEllipse(QPointF(53,36),radius,radius);
        p.setPen(sizeDrag ? active : ink);
        labelFont.setBold(sizeDrag);
        p.setFont(labelFont);
        p.drawText(QRect(9,44,88,16),Qt::AlignCenter,tr("%1 px").arg(size,0,'f',size < 1 ? 2 : 1));
        labelFont.setBold(opacityDrag);
        p.setFont(labelFont);
        p.setPen(opacityDrag ? active : ink);
        p.drawText(QRect(9,60,88,15),Qt::AlignCenter,tr("↕ Opacity"));
        p.drawText(QRect(20,74,66,15),Qt::AlignCenter,tr("%1%").arg(resources()?resources()->opacity()*100:100,0,'f',0));
        p.setPen(QPen(QColor("#8f9698"),1.4));p.drawLine(46,98,60,98);

    }
    QPointer<SkritaWorkspace> ws;
    QPointer<KisViewManager> vm;
    QPointer<KisDocument> document;
    QPointer<QWidget> editor, previousFocus;
    QMetaObject::Connection destroyConnection;
    bool pressed = false, moving = false, tablet = false, cancelledTail = false, suppressMouse = false;
    qint64 pointer = 0;
    QPointF origin;
    QPoint startPosition;
    double maxSize = 1000, startSize = 1, startOpacity = 100;
    SkritaBrush::Axis axis = SkritaBrush::Axis::None;
};
}
QWidget *registerSkritaBrushPuck(SkritaWorkspace *workspace, KisViewManager *view) {
    if (!workspace || !view || !workspace->overlayParent()) return nullptr;
    auto *puck = new BrushPuck(workspace, view);
    auto *toggle = new QAction(QObject::tr("Brush controls"), puck);
    toggle->setObjectName(QStringLiteral("skrita_toggle_brush_puck"));
    toggle->setCheckable(true);
    toggle->setToolTip(QObject::tr("Show or hide the circular Size and Colour pucks. Checked means the brush puck is visible."));
    if (!workspace->registerOverlay(QStringLiteral("brush_puck"), puck, QRect(132,64,108,108), toggle)) { delete puck; return nullptr; }
    toggle->setChecked(!puck->isHidden());
    return puck;
}
