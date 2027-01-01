// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef SKRITA_CANVAS_TOOLS_H
#define SKRITA_CANVAS_TOOLS_H

#include <QAction>
#include <QByteArray>
#include <QTimer>
#include <kis_selection_manager.h>
#include <QHBoxLayout>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QSignalBlocker>
#include <QToolBar>
#include <QToolButton>
#include <QVector>
#include <functional>

#include <kactioncollection.h>
#include <klocalizedstring.h>
#include <KoCanvasController.h>
#include <KoToolManager.h>
#include <KisViewManager.h>
#include <kis_canvas2.h>
#include <kis_node_manager.h>
#include <kis_node.h>
#include <kis_canvas_resource_provider.h>

namespace SkritaCanvasToolsDetail {

class Controls final : public QWidget
{
public:
    Controls(QToolBar *bar, KisViewManager *view)
        : QWidget(bar), m_view(view)
    {
        setObjectName(QStringLiteral("skrita_canvas_tools"));
        setFixedSize(326, 44);
        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(2);
        setStyleSheet(QStringLiteral(
            "QWidget#skrita_canvas_tools QToolButton { border-radius: 0px; padding: 0px 4px; }"
            "QWidget#skrita_canvas_tools QToolButton:checked { background: #d6e6f5; border: 1px solid #6286a5; }"
            "QWidget#skrita_canvas_tools QToolButton::menu-button { background: #e4e6e7; border: 0; border-left: 1px solid #b9bec2; width: 16px; }"
            "QWidget#skrita_canvas_tools QToolButton:disabled { color: #888888; }"
            "QWidget#skrita_canvas_tools QMenu { border-radius: 0px; }"
            "QWidget#skrita_canvas_tools QMenu::item { border-radius: 0px; min-height: 28px; padding: 4px 24px; }"));

        auto *flip = button(layout, i18n("Flip View"), 76);
        flip->setObjectName(QStringLiteral("skrita_flip_view_button"));
        auto *flipAction = proxy(native("mirror_canvas_around_canvas"), i18n("Flip View"),
            i18n("Flip the view left / right around the canvas center. The canvas center stays in place; artwork is unchanged."));
        m_flipAction = flipAction;
        flipAction->setObjectName(QStringLiteral("skrita_flip_view"));
        flip->setDefaultAction(flipAction);
        // The mirror manager blocks QAction signals while synchronizing its
        // three actions. Listen to the controller below as well (shortcut M).
        m_sync.append([this, flipAction] {
            const QSignalBlocker blocker(flipAction);
            flipAction->setChecked(m_view && m_view->canvasBase() &&
                                  m_view->canvasBase()->xAxisMirrored());
        });

        auto *symmetry = button(layout, i18n("Symmetry"), 98);
        symmetry->setObjectName(QStringLiteral("skrita_drawing_symmetry_button"));
        symmetry->setCheckable(true);
        symmetry->setPopupMode(QToolButton::InstantPopup);
        auto *symmetryMenu = new QMenu(symmetry);
        symmetry->setMenu(symmetryMenu);
        symmetryMenu->addSection(i18n("Drawing symmetry"));
        // Krita names these after the reflection direction, not guide direction:
        // hmirror/MirrorX is a vertical line; vmirror/MirrorY a horizontal line.
        symmetryMenu->addAction(proxy(native("hmirror_action"),
            i18n("Vertical guide (left / right)"), i18n("Mirror brush strokes across a vertical dashed guide.")));
        symmetryMenu->addAction(proxy(native("vmirror_action"),
            i18n("Horizontal guide (above / below)"), i18n("Mirror brush strokes across a horizontal dashed guide.")));
        auto *vertical = symmetryMenu->addMenu(i18n("Vertical guide options"));
        addGuideOptions(vertical, "mirrorX");
        auto *horizontal = symmetryMenu->addMenu(i18n("Horizontal guide options"));
        addGuideOptions(horizontal, "mirrorY");
        symmetryMenu->addSeparator();
        auto *off = symmetryMenu->addAction(i18n("Turn off drawing symmetry"));
        QObject::connect(off, &QAction::triggered, this, [this] {
            for (const char *id : {"hmirror_action", "vmirror_action"}) {
                if (auto *action = native(id)) {
                    if (action->isChecked()) action->trigger();
                }
            }
        });
        m_sync.append([this, symmetry, off] {
            auto *provider = m_view ? m_view->canvasResourceProvider() : nullptr;
            const bool active = ready() && provider && (provider->mirrorHorizontal() || provider->mirrorVertical());
            symmetry->setChecked(active);
            off->setEnabled(active);
            symmetry->setToolTip(active
                ? i18n("Drawing symmetry is ON. Drag the round guide handles to move unlocked axes; use the menu to lock, center or hide guides.")
                : i18n("Drawing symmetry is OFF. Choose a vertical or horizontal dashed guide to mirror brush strokes."));
            symmetry->setAccessibleName(active ? i18n("Drawing symmetry on") : i18n("Drawing symmetry off"));
        });

        auto *rectangle = button(layout, i18n("Rectangle"), 48);
        rectangle->setObjectName(QStringLiteral("skrita_rectangle_button"));
        auto *lasso = button(layout, i18n("Lasso"), 48);
        lasso->setObjectName(QStringLiteral("skrita_lasso_button"));
        auto *transform = button(layout, i18n("Transform"), 48);
        transform->setObjectName(QStringLiteral("skrita_transform_button"));
        auto *quick = toolAction("KisToolTransform", i18n("Transform"));
        setQuickButton(rectangle, toolAction("KisToolSelectRectangular", i18n("Rectangle")), Rectangle);
        setQuickButton(lasso, toolAction("KisToolSelectOutline", i18n("Lasso")), Lasso);
        setQuickButton(transform, quick, Transform);

        // Keep additional selection commands off the direct three-button path.
        auto *selection = new QMenu(lasso);
        selection->addAction(toolAction("KisToolSelectElliptical", i18n("Ellipse")));
        selection->addAction(toolAction("KisToolSelectPolygonal", i18n("Polygon")));
        if (auto *action = native("deselect")) selection->addAction(action);
        lasso->setMenu(selection);
        lasso->setPopupMode(QToolButton::DelayedPopup);

        // Only selections initiated from this toolbar enter Quick Transform.
        // Let the selection stroke finish before starting the transform stroke.
        connect(view->selectionManager(), &KisSelectionManager::currentSelectionChanged,
                this, [this, quick] {
            if (m_selectionTool.isEmpty() || !ready()) return;
            QTimer::singleShot(0, this, [this, quick] {
                if (!ready() || m_selectionTool.isEmpty() ||
                    m_view->toolManager()->activeToolId() != m_selectionTool ||
                    !m_view->selectionManager()->havePixelsSelected() || !quick->isEnabled()) return;
                m_selectionTool.clear();
                quick->trigger();
            });
        });

        QObject::connect(view->toolManager(), &KoToolManager::aboutToChangeTool, this,
                         [this] {
            m_selectionTool.clear();
            // A fresh document can have an active layer before the hidden
            // native docker has published a selection. Transform reads the
            // selection list directly, including when invoked by shortcut.
            if (!ready()) return;
            auto *manager = m_view->nodeManager();
            const auto node = manager->activeNode();
            if (node && node->parent() && manager->selectedNodes().isEmpty())
                manager->slotSetSelectedNodes(KisNodeList{node});
        });
        QObject::connect(view->toolManager(), &KoToolManager::toolOptionWidgetsChanged, this,
                         [this] { sync(); });
        QObject::connect(view->toolManager(), &KoToolManager::changedTool, this,
                         [this] { sync(); });
        QObject::connect(view, &KisViewManager::viewChanged, this, [this] {
            m_selectionTool.clear();
            bindCanvas();
            sync();
        });
        QObject::connect(view->canvasResourceProvider(), &KisCanvasResourceProvider::mirrorModeChanged,
                         this, [this] { sync(); });
        QObject::connect(symmetryMenu, &QMenu::aboutToShow, this, [this] { sync(); });
        bindCanvas();
        sync();
    }

    void setCompact(bool compact)
    {
        if (compact == m_compact) return;
        m_compact = compact;
        m_flipAction->setText(compact ? i18n("Flip") : i18n("Flip View"));
        const QList<int> widths = compact ? QList<int>{48, 88, 44, 44, 44} : QList<int>{76, 98, 48, 48, 48};
        int total = 2 * (m_buttons.size() - 1);
        for (int i = 0; i < m_buttons.size(); ++i) {
            m_buttons[i]->setFixedWidth(widths.at(i));
            total += widths.at(i);
        }
        setFixedWidth(total);
    }

private:
    bool ready() const { return m_view && m_view->document() && m_view->canvasBase(); }

    QAction *native(const char *id) const
    {
        return m_view ? m_view->actionCollection()->action(QString::fromLatin1(id)) : nullptr;
    }

    QToolButton *button(QHBoxLayout *layout, const QString &text, int width)
    {
        auto *result = new QToolButton(this);
        result->setText(text);
        result->setAccessibleName(text);
        result->setFixedSize(width, 44);
        result->setToolButtonStyle(Qt::ToolButtonTextOnly);
        result->setFocusPolicy(Qt::TabFocus);
        result->setAutoRaise(true);
        layout->addWidget(result);
        m_buttons.append(result);
        return result;
    }

    QAction *proxy(QAction *source, const QString &text, const QString &tip, bool invert = false)
    {
        auto *result = new QAction(text, this);
        result->setObjectName(QStringLiteral("skrita_canvas_") + (source ? source->objectName() : text));
        result->setToolTip(tip);
        const QPointer<QAction> safeSource(source);
        result->setCheckable(source && source->isCheckable());
        m_sync.append([this, safeSource, result, invert] {
            const QSignalBlocker blocker(result);
            result->setEnabled(ready() && safeSource && safeSource->isEnabled());
            result->setChecked(safeSource && (safeSource->isChecked() != invert));
        });
        if (source) {
            QObject::connect(source, &QAction::changed, this, [this] { sync(); });
            QObject::connect(result, &QAction::triggered, this, [this, safeSource] {
                if (ready() && safeSource && safeSource->isEnabled()) safeSource->trigger();
                sync();
            });
        }
        return result;
    }

    void addGuideOptions(QMenu *menu, const char *prefix)
    {
        const QByteArray base(prefix);
        menu->addAction(proxy(native(QByteArray(base + "-lock").constData()), i18n("Lock guide position"),
            i18n("Keep this symmetry guide fixed while drawing near its handle.")));
        menu->addAction(proxy(native(QByteArray(base + "-hideDecorations").constData()), i18n("Show dashed guide"),
            i18n("Show the native dashed symmetry guide and its unlocked movement handle."), true));
        menu->addAction(proxy(native(QByteArray(base + "-moveToCenter").constData()), i18n("Center guide on canvas"),
            i18n("Return this symmetry axis to the canvas center.")));
    }

    enum QuickIcon { Rectangle, Lasso, Transform };

    static void setQuickButton(QToolButton *button, QAction *action, QuickIcon icon)
    {
        QPixmap pixels(64, 64);
        pixels.fill(Qt::transparent);
        QPainter painter(&pixels);
        painter.scale(2,2);
        painter.setRenderHint(QPainter::Antialiasing);
        const QColor ink("#484d51");
        if (icon == Rectangle) {
            painter.setPen(QPen(ink, 1.4, Qt::DashLine));
            painter.drawRect(QRectF(2,4,21,17));
        } else if (icon == Lasso) {
            painter.setPen(QPen(ink, 1.6));
            QPainterPath loop;
            loop.moveTo(15,24);
            loop.cubicTo(10,18,4,17,5,21);
            loop.cubicTo(6,25,23,17,23,11);
            loop.cubicTo(23,-2,0,4,2,13);
            loop.cubicTo(3,17,6,18,11,19);
            painter.drawPath(loop);
        }
        painter.translate(icon == Transform ? QPoint(16,16) : QPoint(22,22));
        if (icon != Transform) painter.scale(.65,.65);
        painter.setPen(QPen(ink, 2));
        painter.setBrush(ink);
        for (int i=0; i<4; ++i) {
            painter.drawLine(0,0,0,-10);
            painter.drawPolygon(QPolygon(QVector<QPoint>{QPoint(0,-13),QPoint(-3,-9),QPoint(3,-9)}));
            painter.rotate(90);
        }
        painter.end();
        action->setIcon(QIcon(pixels));
        action->setToolTip(action->text() + QStringLiteral(" — ") + action->toolTip());
        button->setDefaultAction(action);
        button->setIconSize(QSize(28,28));
        button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    }

    QAction *toolAction(const char *id, const QString &text)
    {
        const QString toolId = QString::fromLatin1(id);
        const QPointer<QAction> source(native(id));
        const bool transform = toolId == QStringLiteral("KisToolTransform");
        auto *result = new QAction(text, this);
        result->setObjectName(QStringLiteral("skrita_canvas_tool_") + toolId);
        result->setCheckable(true);
        result->setToolTip(transform
            ? i18n("Transform the selection or current layer. Drag the outer ring to move, the arc to rotate, the center to scale, or the top wedge to stretch.")
            : i18n("Draw a selection to bring up the transform puck."));
        m_sync.append([this, source, result, toolId] {
            const QSignalBlocker blocker(result);
            result->setEnabled(ready() && source && source->isEnabled());
            result->setChecked(ready() && m_view->toolManager()->activeToolId() == toolId);
        });
        if (source) connect(source, &QAction::changed, this, [this] { sync(); });
        connect(result, &QAction::triggered, this, [this, source, toolId, transform] {
            if (!ready() || !source || !source->isEnabled()) return;
            if (m_view->toolManager()->activeToolId() != toolId) source->trigger();
            if (!transform) m_selectionTool = toolId;
            sync();
        });
        return result;
    }

    void bindCanvas()
    {
        QObject::disconnect(m_mirrorConnection);
        if (ready()) m_view->canvasBase()->canvasWidget()->setProperty("skritaQuickTransform", true);
        if (m_view && m_view->toolManager()->activeCanvasController()) {
            auto *controller = m_view->toolManager()->activeCanvasController();
            m_mirrorConnection = QObject::connect(controller->proxyObject,
                &KoCanvasControllerProxyObject::documentMirrorStatusChanged, this,
                [this] { sync(); });
        }
    }

    void sync()
    {
        setEnabled(ready());
        for (const auto &update : m_sync) update();
    }

    QPointer<KisViewManager> m_view;
    QString m_selectionTool;
    QList<QToolButton *> m_buttons;
    QAction *m_flipAction = nullptr;
    bool m_compact = false;
    QVector<std::function<void()>> m_sync;
    QMetaObject::Connection m_mirrorConnection;
};

} // namespace SkritaCanvasToolsDetail

inline void addSkritaCanvasTools(QToolBar *bar, KisViewManager *view)
{
    if (!bar || !view || bar->findChild<QWidget *>(QStringLiteral("skrita_canvas_tools"))) return;
    bar->addWidget(new SkritaCanvasToolsDetail::Controls(bar, view));
}

#endif // SKRITA_CANVAS_TOOLS_H
