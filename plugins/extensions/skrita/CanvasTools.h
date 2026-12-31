// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef SKRITA_CANVAS_TOOLS_H
#define SKRITA_CANVAS_TOOLS_H

#include <QAction>
#include <QByteArray>
#include <QDialog>
#include <QEvent>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QLayout>
#include <QMenu>
#include <QPointer>
#include <QScreen>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVector>
#include <functional>

#include <kactioncollection.h>
#include <klocalizedstring.h>
#include <KoCanvasController.h>
#include <KoToolBase.h>
#include <KoToolManager.h>
#include <KisViewManager.h>
#include <kis_canvas2.h>
#include <kis_node_manager.h>
#include <kis_node.h>
#include <kis_canvas_resource_provider.h>

namespace SkritaCanvasToolsDetail {

// Borrow the real option widgets, retaining their signals and current values.
// Restore the exact native layout slots on close, tool/view switch or teardown.
// No duplicate tool instances, private tool APIs, or stock docker visibility.
class NativeOptionsPanel final : public QDialog
{
public:
    explicit NativeOptionsPanel(QWidget *parent)
        : QDialog(parent, Qt::Tool | Qt::WindowTitleHint | Qt::WindowCloseButtonHint)
    {
        setObjectName(QStringLiteral("skrita_canvas_tool_options"));
        setModal(false);
        auto *layout = new QVBoxLayout(this);
        auto *hint = new QLabel(i18n("Keep drawing on the canvas while adjusting these options."), this);
        hint->setWordWrap(true);
        layout->addWidget(hint);
        auto *scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        m_content = new QWidget(scroll);
        m_layout = new QVBoxLayout(m_content);
        m_layout->setContentsMargins(0, 0, 0, 0);
        m_layout->setAlignment(Qt::AlignTop);
        scroll->setWidget(m_content);
        layout->addWidget(scroll);
        setStyleSheet(QStringLiteral(
            "QDialog#skrita_canvas_tool_options { border-radius: 0px; }"
            "QDialog#skrita_canvas_tool_options QAbstractButton,"
            "QDialog#skrita_canvas_tool_options QComboBox,"
            "QDialog#skrita_canvas_tool_options QAbstractSpinBox,"
            "QDialog#skrita_canvas_tool_options QLineEdit { border-radius: 0px; }"));
    }

    ~NativeOptionsPanel() override { releaseWidgets(); }

    void showOptions(KoToolBase *tool, const QString &title, QWidget *anchor)
    {
        hide();
        releaseWidgets();
        if (!tool || !anchor) return;
        for (const QPointer<QWidget> &widget : tool->optionWidgets()) {
            if (!widget) continue;
            Borrowed item;
            item.widget = widget;
            item.parent = widget->parentWidget();
            item.wasHidden = widget->isHidden();
            if (item.parent && item.parent->layout()) {
                item.layout = item.parent->layout();
                item.placeholder = new QWidget(item.parent);
                // replaceWidget searches sub-layouts, including KoToolDocker's
                // nested grid, and leaves its row/column/stretch unchanged.
                if (auto *old = item.layout->replaceWidget(widget, item.placeholder)) {
                    delete old;
                    item.placeholder->hide();
                } else {
                    delete item.placeholder.data();
                    item.placeholder = nullptr;
                }
            }
            m_borrowed.append(item);
            m_layout->addWidget(widget);
            widget->show();
        }
        if (m_borrowed.isEmpty()) return;
        setWindowTitle(title);
        setAccessibleName(title);
        QPoint pos = anchor->mapToGlobal(QPoint(0, anchor->height()));
        if (auto *screen = QGuiApplication::screenAt(pos)) {
            const QRect available = screen->availableGeometry();
            resize(qMin(460, available.width()), qMin(560, available.height()));
            pos.setX(qBound(available.left(), pos.x(), available.right() - width() + 1));
            pos.setY(qBound(available.top(), pos.y(), available.bottom() - height() + 1));
        }
        move(pos);
        show();
        raise();
    }

protected:
    void hideEvent(QHideEvent *event) override
    {
        releaseWidgets();
        QDialog::hideEvent(event);
    }

private:
    struct Borrowed {
        QPointer<QWidget> widget;
        QPointer<QWidget> parent;
        QPointer<QWidget> placeholder;
        QPointer<QLayout> layout;
        bool wasHidden = true;
    };

    void releaseWidgets()
    {
        for (const auto &item : m_borrowed) {
            // A native host may have reclaimed a widget during document close.
            // Never move it back from that new owner or delete native widgets.
            if (item.widget && item.widget->parentWidget() == m_content) {
                m_layout->removeWidget(item.widget);
                item.widget->hide();
                item.widget->setParent(item.parent);
                if (item.layout && item.placeholder) {
                    delete item.layout->replaceWidget(item.placeholder, item.widget);
                }
                if (item.parent) item.widget->setVisible(!item.wasHidden);
            }
            delete item.placeholder.data();
        }
        m_borrowed.clear();
    }

    QWidget *m_content = nullptr;
    QVBoxLayout *m_layout = nullptr;
    QVector<Borrowed> m_borrowed;
};

class Controls final : public QWidget
{
public:
    Controls(QToolBar *bar, KisViewManager *view)
        : QWidget(bar), m_view(view)
    {
        setObjectName(QStringLiteral("skrita_canvas_tools"));
        // 76 + 98 + 78 + 102 + 3*2 = 360 DIP, independent of icon theme.
        setFixedSize(360, 44);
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
        m_options = new NativeOptionsPanel(bar->window());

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

        auto *lasso = button(layout, i18n("Lasso"), 78);
        lasso->setObjectName(QStringLiteral("skrita_lasso_button"));
        lasso->setDefaultAction(toolAction("KisToolSelectOutline", i18n("Lasso"), lasso, true));
        lasso->setPopupMode(QToolButton::MenuButtonPopup);
        auto *selection = new QMenu(lasso);
        lasso->setMenu(selection);
        selection->addAction(toolAction("KisToolSelectOutline", i18n("Lasso options..."), lasso, true));
        selection->addAction(toolAction("KisToolSelectPolygonal", i18n("Polygon selection..."), lasso, true));
        selection->addAction(toolAction("KisToolSelectRectangular", i18n("Rectangle selection..."), lasso, true));
        selection->addAction(toolAction("KisToolSelectElliptical", i18n("Ellipse selection..."), lasso, true));
        selection->addSeparator();
        for (const char *id : {"deselect", "reselect", "select_all", "invert_selection", "toggle_display_selection"}) {
            if (auto *action = native(id)) selection->addAction(action);
        }
        selection->addSeparator();
        for (const char *id : {"edit_cut", "edit_copy", "edit_paste", "copy_selection_to_new_layer", "cut_selection_to_new_layer"}) {
            if (auto *action = native(id)) selection->addAction(action);
        }

        auto *transform = button(layout, i18n("Transform"), 102);
        transform->setObjectName(QStringLiteral("skrita_transform_button"));
        transform->setDefaultAction(toolAction("KisToolTransform", i18n("Transform"), transform, true));
        transform->setPopupMode(QToolButton::MenuButtonPopup);
        auto *transforms = new QMenu(transform);
        transform->setMenu(transforms);
        transforms->addAction(toolAction("KisToolTransform", i18n("Transform options..."), transform, true));
        transforms->addAction(toolAction("KisToolMove", i18n("Move tool options..."), transform, true));
        transforms->addSeparator();
        if (auto *action = native("deselect")) transforms->addAction(action);

        QObject::connect(view->toolManager(), &KoToolManager::aboutToChangeTool, this,
                         [this] {
            if (m_options) m_options->hide();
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
                         [this] { if (m_options) m_options->hide(); sync(); });
        QObject::connect(view->toolManager(), &KoToolManager::changedTool, this,
                         [this] { sync(); });
        QObject::connect(view, &KisViewManager::viewChanged, this, [this] {
            if (m_options) m_options->hide();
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
        // Keep split-button labels clear of their popup arrows on small screens.
        if (compact == m_compact) return;
        m_compact = compact;
        m_flipAction->setText(compact ? i18n("Flip") : i18n("Flip View"));
        const QList<int> widths = compact ? QList<int>{48, 88, 72, 98} : QList<int>{76, 98, 78, 102};
        int total = 6;
        for (int i = 0; i < m_buttons.size(); ++i) {
            m_buttons[i]->setFixedWidth(widths.at(i));
            total += widths.at(i);
        }
        setFixedWidth(total);
    }

    ~Controls() override { delete m_options.data(); }

protected:
    void hideEvent(QHideEvent *event) override
    {
        if (m_options) m_options->hide();
        QWidget::hideEvent(event);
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

    QAction *toolAction(const char *id, const QString &text, QWidget *anchor, bool showOptions)
    {
        const QString toolId = QByteArray(id) == "KisToolMove" ? QStringLiteral("KritaTransform/KisToolMove") : QString::fromLatin1(id);
        QAction *source = m_view->actionCollection()->action(QStringLiteral("KritaShape/") + toolId);
        if (!source) source = native(id);
        const QPointer<QAction> safeSource(source);
        auto *result = new QAction(text, this);
        result->setObjectName(QStringLiteral("skrita_canvas_tool_") + toolId);
        result->setCheckable(true);
        result->setToolTip(toolId == QStringLiteral("KisToolTransform")
            ? i18n("Transform the selection, or the current layer when nothing is selected. Options include mode, scale, rotation, apply and reset.")
            : toolId == QStringLiteral("KritaTransform/KisToolMove")
                ? i18n("Move layer content using Krita's native move tool and target options.")
                : i18n("Select with this tool and open its options, including replace, add, subtract, intersect and selection edge settings."));
        m_sync.append([this, safeSource, result, toolId] {
            const QSignalBlocker blocker(result);
            result->setEnabled(ready() && safeSource && safeSource->isEnabled());
            result->setChecked(ready() && m_view->toolManager()->activeToolId() == toolId);
        });
        if (source) QObject::connect(source, &QAction::changed, this, [this] { sync(); });
        QObject::connect(result, &QAction::triggered, this,
                         [this, safeSource, toolId, anchor, showOptions] {
            if (!ready() || !safeSource || !safeSource->isEnabled()) return;
            // Re-selecting a live transform must not restart/commit its stroke.
            if (m_view->toolManager()->activeToolId() != toolId) safeSource->trigger();
            sync();
            if (showOptions && m_options && m_view->toolManager()->activeToolId() == toolId) {
                auto *tool = m_view->toolManager()->toolById(m_view->canvasBase(), toolId);
                m_options->showOptions(tool, i18n("%1 options", safeSource->text().remove(QLatin1Char('&'))), anchor);
            }
        });
        return result;
    }

    void bindCanvas()
    {
        QObject::disconnect(m_mirrorConnection);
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
    QPointer<NativeOptionsPanel> m_options;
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
