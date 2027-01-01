// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "SkritaWorkspace.h"
#include "brushes/PaletteStyle.h"
#include <QKeyEvent>
#include <QMouseEvent>
#include <QSettings>
#include <QToolButton>

namespace Skrita {
inline QToolButton *closeButton(QWidget *parent, const QString &id, const QString &name, int size = 36)
{
    auto button = new QToolButton(parent);
    button->setObjectName(QStringLiteral("skrita_close_") + id);
    button->setAccessibleName(name);
    button->setToolTip(name);
    button->setIcon(SkritaVisual::icon(SkritaVisual::Close));
    button->setFixedSize(size, size);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::TabFocus);
    return button;
}

// Positions are local to the canvas. Keep the complete panel reachable on resize.
class PanelGrip final : public QToolButton
{
public:
    PanelGrip(SkritaWorkspace *ws, QWidget *panel, const QString &id, const QString &name)
        : QToolButton(panel), m_panel(panel), m_key("overlays/" + id + "/position")
    {
        setObjectName("skrita_move_" + id);
        setAccessibleName(name);
        setToolTip(name);
        setCursor(Qt::SizeAllCursor);
        setIcon(SkritaVisual::icon(SkritaVisual::Grip));
        setAutoRaise(true);
        setFixedSize(32, 36);
        QSettings cfg(QSettings::IniFormat, QSettings::UserScope, "krita", "skrita-workspace");
        m_position = cfg.value(m_key);
        connect(ws, &SkritaWorkspace::cancelInteractions, this, [this] { cancel(); });
        connect(ws, &SkritaWorkspace::layoutReset, this, [this] {
            m_position.clear();
            place(m_default);
        });
    }
    void place(QPoint fallback)
    {
        m_default = fallback;
        if (!m_dragging) moveTo(m_position.isValid() ? m_position.toPoint() : fallback);
    }

protected:
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton) return;
        m_panel->raise();
        m_start = m_panel->pos();
        m_origin = e->globalPos();
        m_dragging = true;
        setFocus(Qt::MouseFocusReason);
        e->accept();
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (m_dragging) moveTo(m_start + e->globalPos() - m_origin);
        e->accept();
    }
    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton || !m_dragging) return;
        m_dragging = false;
        moveTo(m_start + e->globalPos() - m_origin);
        m_position = m_panel->pos();
        QSettings cfg(QSettings::IniFormat, QSettings::UserScope, "krita", "skrita-workspace");
        cfg.setValue(m_key, m_position);
        e->accept();
    }
    bool event(QEvent *e) override
    {
        if (m_dragging && (e->type() == QEvent::Hide || e->type() == QEvent::UngrabMouse ||
                           (e->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape))) {
            cancel();
            if (e->type() == QEvent::KeyPress) return true;
        }
        return QToolButton::event(e);
    }

private:
    void moveTo(QPoint point)
    {
        const auto parent = m_panel->parentWidget();
        m_panel->move(qBound(0, point.x(), qMax(0, parent->width() - m_panel->width())),
                      qBound(0, point.y(), qMax(0, parent->height() - m_panel->height())));
    }
    void cancel()
    {
        if (m_dragging) moveTo(m_start);
        m_dragging = false;
    }
    QWidget *m_panel;
    QString m_key;
    QVariant m_position;
    QPoint m_default, m_start, m_origin;
    bool m_dragging = false;
};
}
