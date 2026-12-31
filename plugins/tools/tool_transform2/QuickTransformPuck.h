// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QRegularExpression>
#include <QTabletEvent>
#include <QWidget>
#include <climits>
#include <cmath>
#include <functional>
#include <klocalizedstring.h>

// All distances are logical screen pixels. Keep gesture coordinates global so
// moving the widget underneath the pointer cannot feed back into the drag.
class QuickTransformPuck final : public QWidget
{
public:
    enum Zone { Outside, Move, Rotate, Stretch, Scale, Apply };
    std::function<void()> begin;
    std::function<QString(Zone, QPointF, double, bool)> change;
    std::function<void(bool)> finish;

    explicit QuickTransformPuck(QWidget *canvas) : QWidget(canvas)
    {
        setObjectName(QStringLiteral("skrita_transform_puck"));
        setAccessibleName(i18n("Quick Transform"));
        setFixedSize(168, 168);
        setMouseTracking(true);
        setCursor(Qt::ArrowCursor);
        setAttribute(Qt::WA_NoMousePropagation);
        setAttribute(Qt::WA_TabletTracking);
        setMask(QRegion(0, 0, 165, 165, QRegion::Ellipse) | QRegion(80, 0, 68, 83)
                | QRegion(80, 18, 86, 65) | QRegion(126, 0, 40, 40, QRegion::Ellipse));
        const auto overlays = canvas->window()->findChildren<QWidget *>(QRegularExpression(QStringLiteral("^skrita_overlay_")));
        for (auto *overlay : overlays) palettes.append(overlay);
        qApp->installEventFilter(this);
    }

    void place(QPoint center, bool avoidPalettes = true)
    {
        const auto clamp = [this](QPoint topLeft) {
            return QPoint(qBound(0, topLeft.x(), qMax(0, parentWidget()->width() - width())),
                          qBound(0, topLeft.y(), qMax(0, parentWidget()->height() - height())));
        };
        QPoint best = clamp(center - QPoint(82,82));
        if (avoidPalettes) {
            // A palette above the canvas must not cover the checkmark. Try the
            // nearest free position beside any overlapping palette on release.
            QList<QRect> occupied;
            QList<QPoint> candidates{best};
            for (const auto &palette : palettes) {
                if (!palette || !palette->isVisible()) continue;
                const QPoint pos = parentWidget()->mapFromGlobal(palette->mapToGlobal(QPoint()));
                const QRect obstacle = QRect(pos, palette->size()).adjusted(-4,-4,4,4);
                occupied.append(obstacle);
                candidates << clamp(QPoint(obstacle.left()-width(), best.y()))
                           << clamp(QPoint(obstacle.right()+1, best.y()))
                           << clamp(QPoint(best.x(), obstacle.top()-height()))
                           << clamp(QPoint(best.x(), obstacle.bottom()+1));
            }
            int lowest = INT_MAX;
            for (const QPoint &point : candidates) {
                int cost = (point - candidates.first()).manhattanLength();
                for (const QRect &obstacle : occupied) {
                    QRect overlap = QRect(point,size()).intersected(obstacle);
                    cost += overlap.width() * overlap.height();
                }
                if (cost < lowest) { best = point; lowest = cost; }
            }
        }
        move(best);
    }

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (!isVisible()) return false;
        if (event->type() == QEvent::ApplicationDeactivate && drag != Outside) {
            drag = Outside;
            feedback.clear();
            update();
        }
        if (object == parentWidget() && event->type() == QEvent::Resize) place(pos() + QPoint(82,82));
        if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            auto *target = qobject_cast<QWidget *>(object);
            if (!target || target->window() != window() || QApplication::activePopupWidget() ||
                (key->key() != Qt::Key_Escape && key->key() != Qt::Key_Return && key->key() != Qt::Key_Enter))
                return false;
            key->accept();
            if (event->type() == QEvent::KeyPress && !key->isAutoRepeat()) finish(key->key() != Qt::Key_Escape);
            return true;
        }
        return false;
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(width() / 264., height() / 264.);
        const Zone selected = drag == Outside ? hover : drag;
        const QColor edge(53, 54, 55, 170), blue(14, 119, 212);
        const QRectF middle(33, 33, 192, 192);
        QPainterPath body;
        body.moveTo(129, 2);
        body.lineTo(229, 2);
        body.quadTo(257, 2, 257, 33);
        body.lineTo(257, 129);
        body.arcTo(QRectF(2, 2, 255, 254), 0, -270);
        body.closeSubpath();
        p.setPen(QPen(edge, 3));
        p.fillPath(body, QColor(77, 77, 78, drag == Outside ? 182 : 123));
        p.drawPath(body);
        QPainterPath rotation, wedge, center;
        rotation.moveTo(129, 129);
        rotation.arcTo(middle, 135, 270);
        rotation.closeSubpath();
        wedge.moveTo(129, 129);
        wedge.arcTo(middle, 45, 90);
        wedge.closeSubpath();
        center.addEllipse(QPointF(129, 129), 49, 49);
        rotation = rotation.subtracted(center);
        wedge = wedge.subtracted(center);
        QPainterPath ring = body.subtracted(center.united(rotation).united(wedge));
        p.drawPath(rotation);
        p.drawPath(wedge);
        p.drawPath(center);
        if (selected != Outside && selected != Apply) {
            p.setPen(QPen(Qt::white, 3));
            p.setBrush(blue);
            p.drawPath(selected == Move ? ring : selected == Rotate ? rotation :
                       selected == Stretch ? wedge : center);
        }
        p.setPen(QPen(edge, 2));
        p.setBrush(selected == Apply ? blue : Qt::transparent);
        p.drawEllipse(QPointF(231, 28), 19, 19);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::white, 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(QPolygonF(QVector<QPointF>{{221,29},{227,35},{242,20}}));
        p.setPen(QPen(Qt::white, 3));
        p.drawArc(QRectF(56,56,146,146), 202*16, 136*16);
        p.setBrush(QColor(120,120,120));
        p.drawEllipse(QPointF(129,202), 6, 6);
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::white);
        p.drawPolygon(QPolygonF(QVector<QPointF>{{58,147},{58,164},{70,159}}));
        p.drawPolygon(QPolygonF(QVector<QPointF>{{200,147},{200,164},{188,159}}));
        p.save();
        p.translate(129,129);
        for (int i = 0; i < 4; ++i) {
            p.drawPolygon(QPolygonF(QVector<QPointF>{{0,-119},{-10,-108},{10,-108}}));
            p.rotate(90);
        }
        p.restore();
        p.drawRect(123,55,12,12);
        for (int n : {0, 5}) {
            p.drawRect(123,45+n,12,3);
            p.drawRect(137+n,55,3,12);
        }
        p.setPen(QPen(Qt::white, 3));
        p.setBrush(Qt::NoBrush);
        if (feedback.isEmpty()) {
            p.drawRect(113,113,32,32);
            p.drawRect(120,120,18,18);
        } else {
            QFont f = font();
            f.setPixelSize(20);
            f.setBold(true);
            p.setFont(f);
            p.drawText(QRect(80,85,98,88), Qt::AlignCenter, feedback);
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) press(event->screenPos(), false);
    }
    void mouseMoveEvent(QMouseEvent *event) override { track(event->screenPos(), false, false); }
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) track(event->screenPos(), false, true);
    }
    void tabletEvent(QTabletEvent *event) override
    {
        event->accept();
        if (event->type() == QEvent::TabletPress) press(event->globalPosF(), true);
        else track(event->globalPosF(), true, event->type() == QEvent::TabletRelease);
    }
    void leaveEvent(QEvent *) override { highlight(Outside); }

private:
    Zone hit(QPointF global) const
    {
        const QPointF point = (global - mapToGlobal(QPoint())) * (264. / width());
        if (QLineF(point, QPointF(231,28)).length() <= 26) return Apply;
        const QPointF d = point - QPointF(129,129);
        const double r = std::hypot(d.x(), d.y());
        if (r <= 49) return Scale;
        if (r <= 96) return -d.y() > qAbs(d.x()) ? Stretch : Rotate;
        return rect().contains(mapFromGlobal(global.toPoint())) ? Move : Outside;
    }

    void highlight(Zone zone)
    {
        if (zone == hover) return;
        hover = zone;
        switch (zone) {
        case Move: setToolTip(i18n("Move artwork")); break;
        case Rotate: setToolTip(i18n("Drag in a circle to rotate")); break;
        case Stretch: setToolTip(i18n("Stretch horizontally or vertically")); break;
        case Scale: setToolTip(i18n("Drag up to enlarge or down to shrink")); break;
        case Apply: setToolTip(i18n("Apply (Enter). Press Esc to cancel.")); break;
        default: setToolTip(QString()); break;
        }
        update();
    }

    void press(QPointF global, bool pen)
    {
        if (drag != Outside || !isVisible()) return;
        drag = hit(global);
        tablet = pen;
        origin = global;
        pivot = mapToGlobal(QPoint(82,82));
        if (drag != Outside && drag != Apply) begin();
        update();
    }

    void track(QPointF global, bool pen, bool release)
    {
        if (!isVisible()) return;
        if (drag == Outside) {
            highlight(hit(global));
            return;
        }
        if (tablet != pen) return;
        const Zone zone = drag;
        if (release) drag = Outside;
        if (zone == Apply) {
            if (release && hit(global) == Apply) finish(true);
            return;
        }
        const QPointF a = origin - pivot, b = global - pivot;
        const double angle = std::atan2(a.x()*b.y() - a.y()*b.x(), QPointF::dotProduct(a, b));
        const QPointF delta = global - origin;
        if (zone == Move) place(parentWidget()->mapFromGlobal((pivot + delta).toPoint()), release);
        feedback = change(zone, delta, angle, release);
        if (release) {
            feedback.clear();
            highlight(hit(global));
        }
        update();
    }

    QList<QPointer<QWidget>> palettes;
    Zone drag = Outside, hover = Outside;
    bool tablet = false;
    QPointF origin, pivot;
    QString feedback;
};
