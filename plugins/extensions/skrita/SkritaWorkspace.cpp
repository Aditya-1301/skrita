// SPDX-License-Identifier: GPL-2.0-or-later
#include "SkritaWorkspace.h"
#include "brushes/SkritaBrushPalette.h"
#include "brushpuck/BrushPuck.h"
#include "lagoon/Lagoon.h"
#include "layers/SkritaLayers.h"
#include "colourpuck/SkritaColourPuck.h"

#include <QApplication>
#include <QScopedPointer>
#include <QSet>
#include <KConfigGroup>
#include <KSharedConfig>
#include <KisPart.h>
#include <QDockWidget>
#include <QEvent>
#include <QFile>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMdiSubWindow>
#include <QSettings>
#include <QStatusBar>
#include <QStackedWidget>
#include <QScopedValueRollback>
#include <KoIcon.h>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QDebug>
#include <kpluginfactory.h>
#include <klocalizedstring.h>
#include <KisMainWindow.h>
#include <KisViewManager.h>
#include <KisView.h>
#include <KisDocument.h>
#include <KisResourceServerProvider.h>
#include <kis_workspace_resource.h>
#include <kis_action.h>
#include <kis_config.h>
#include <kactioncollection.h>
#include <input/kis_input_profile_manager.h>
#include <input/kis_input_profile.h>
#include <input/kis_shortcut_configuration.h>

K_PLUGIN_FACTORY_WITH_JSON(SkritaWorkspaceFactory, "kritaskrita.json", registerPlugin<SkritaWorkspace>();)

namespace {
QIcon toolbarIcon(const QString &name)
{
    // The toolbar has a light local surface even when Krita uses a dark theme.
    for (const auto &prefix : {QStringLiteral(":/pics/dark_"), QStringLiteral(":/dark_")}) {
        const QString path = prefix + name + QStringLiteral(".svg");
        if (QFile::exists(path)) return QIcon(path);
    }
    return KisIconUtils::loadIcon(name);
}

void setToolbarIcon(QToolButton *button, QAction *action, const QString &name)
{
    if (!button) return;
    const QIcon icon = toolbarIcon(name);
    button->setIcon(icon);
    // Native action state changes must retain its local presentation without
    // changing the shared action's icon in menus or the Advanced workspace.
    QObject::connect(action, &QAction::changed, button, [button, icon] { button->setIcon(icon); });
}

// Separate file: never store the minimal layout in Krita's normal workspace entry.
QSettings *settings(QObject *owner)
{
    return new QSettings(QSettings::IniFormat, QSettings::UserScope,
                         QStringLiteral("krita"), QStringLiteral("skrita-workspace"), owner);
}
}

SkritaWorkspace::SkritaWorkspace(QObject *parent, const QVariantList &)
    : KisActionPlugin(parent)
{
    if (qEnvironmentVariable("SKRITA_WORKSPACE") != QStringLiteral("1") || !viewManager()) return;
    m_window = viewManager()->mainWindow();
    if (!m_window) return;
    // View plugins are constructed inside KisMainWindow's constructor, before
    // XMLGUI and workspace restoration. A queued callback can run in one of
    // Krita's nested startup event loops, so it is not a readiness barrier.
    connect(m_window, &KisMainWindow::guiLoadingFinished, this, [this] {
        initialize();
        queueWorkspaceRefresh();
    });
}

SkritaWorkspace::~SkritaWorkspace()
{
    Q_EMIT cancelInteractions();
    // Close-event recovery runs before Krita serializes state. Never call into
    // a partially destroyed KisMainWindow/KisViewManager here.
}

void SkritaWorkspace::initialize()
{
    if (m_initialized || !m_window || !m_window->centralWidget()) return;
    m_initialized = true;
    QSet<QString> usedKeys;
    for (const auto &window : KisPart::instance()->mainWindows()) {
        if (window) usedKeys.insert(window->property("skrita_snapshot_key").toString());
    }
    int slot = 1;
    do { m_normalKey = QStringLiteral("normal/window%1").arg(slot++); }
    while (usedKeys.contains(m_normalKey));
    m_window->setProperty("skrita_snapshot_key", m_normalKey);
    auto makeAction = [this](const char *id, const QString &text) {
        auto action = createAction(QString::fromLatin1(id));
        action->setText(text);
        action->setShortcutContext(Qt::WindowShortcut);
        m_window->addAction(action);
        return action;
    };
    m_toggle = makeAction("skrita_toggle_workspace", i18n("Skrita workspace"));
    m_toggle->setCheckable(true);
    m_restore = makeAction("skrita_restore_normal_workspace", i18n("Restore normal workspace"));
    m_reset = makeAction("skrita_reset_layout", i18n("Reset Skrita layout"));
    connect(m_toggle, &QAction::triggered, this, &SkritaWorkspace::toggleWorkspace);
    connect(m_restore, &QAction::triggered, this, &SkritaWorkspace::restoreNormalWorkspace);
    connect(m_reset, &QAction::triggered, this, &SkritaWorkspace::resetLayout);

    // Add to the existing View menu; no replacement XMLGUI or core edits.
    for (QAction *entry : m_window->menuBar()->actions()) {
        if (entry->menu() && entry->menu()->objectName() == QStringLiteral("view")) {
            entry->menu()->addSeparator();
            entry->menu()->addAction(m_toggle);
            entry->menu()->addAction(m_restore);
            entry->menu()->addAction(m_reset);
        }
    }
    m_toolbar = new QToolBar(i18n("Skrita"), m_window);
    m_toolbar->setObjectName(QStringLiteral("skrita_compact_toolbar"));
    m_toolbar->setMovable(false);
    m_toolbar->setFloatable(false);
    m_toolbar->setMinimumHeight(48);
    m_toolbar->setIconSize(QSize(24, 24));
    m_toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    // Style this toolbar only: keep Krita's canvas and native theme untouched.
    m_toolbar->setStyleSheet(QStringLiteral(
        "QToolBar#skrita_compact_toolbar { background: #f1f1f1; color: #505050; border: 1px solid #bcbcbc; spacing: 2px; }"
        "QToolBar#skrita_compact_toolbar QLabel { color: #505050; }"
        "QToolBar#skrita_compact_toolbar QToolButton { color: #505050; background: transparent; border: 1px solid transparent; border-radius: 3px; }"
        "QToolBar#skrita_compact_toolbar QToolButton:hover { background: #ffffff; border-color: #c4c4c4; }"
        "QToolBar#skrita_compact_toolbar QToolButton:checked { background: #d6e6f5; border-color: #8aa9c4; }"));
    m_window->addToolBar(Qt::TopToolBarArea, m_toolbar);
    auto file = new QToolButton(m_toolbar);
    file->setText(i18n("File"));
    file->setAccessibleName(i18n("File and workspace"));
    file->setToolTip(i18n("File and workspace"));
    file->setIcon(toolbarIcon(QStringLiteral("document-open")));
    file->setToolButtonStyle(Qt::ToolButtonIconOnly);
    file->setPopupMode(QToolButton::InstantPopup);
    auto menu = new QMenu(file);
    for (const char *id : {"file_new", "file_open", "file_save", "file_save_as", "file_export_file"}) {
        if (auto action = nativeAction(id)) menu->addAction(action);
    }
    menu->addSeparator();
    m_reset->setIcon(koIcon("view-refresh"));
    m_restore->setIcon(koIcon("configure"));
    menu->addAction(m_reset);
    menu->addAction(m_restore);
    file->setMenu(menu);
    m_toolbar->addWidget(file);
    // Native export opens Krita's format chooser (including PNG) and keeps
    // document conversion, options, error handling and save state upstream.
    addNativeAction("file_export_file");
    for (const char *id : {"edit_undo", "edit_redo", "KritaShape/KisToolBrush", "erase_action", "mirror_canvas"}) addNativeAction(id);
    m_toolbar->addSeparator();
    // Keep a compact insertion point for component toggles. Layout reset and
    // Advanced workspace remain reachable in the File menu.
    m_toolbar->addSeparator()->setObjectName(QStringLiteral("skrita_component_anchor"));
    m_title = new QLabel(m_toolbar);
    m_title->setMaximumWidth(160);
    m_title->setTextInteractionFlags(Qt::NoTextInteraction);
    m_toolbar->addWidget(m_title);
    for (auto button : m_toolbar->findChildren<QToolButton *>()) {
        button->setMinimumSize(44, 44);
        button->setFocusPolicy(Qt::TabFocus); // Keyboard reachable, mouse keeps canvas focus.
    }
    m_toolbar->hide();
    m_window->installEventFilter(this);
    overlayParent()->installEventFilter(this);
    if (auto stack = qobject_cast<QStackedWidget *>(overlayParent())) {
        connect(stack, &QStackedWidget::currentChanged, this, [this] { queueWorkspaceRefresh(); });
    }
    qApp->installEventFilter(this);
    connect(m_window, &KisMainWindow::activeViewChanged, this, [this] {
        updateDocument();
        queueWorkspaceRefresh();
    });
    connect(viewManager(), &KisViewManager::viewChanged, this, [this] {
        // The main window's activeView can still name the outgoing view here.
        // Restore before the last document closes and Krita serializes its
        // document layout into the welcome-page recovery state.
        if (!viewManager()->document()) restoreNormalWorkspace();
        updateDocument();
    });
    connect(m_window, &KisMainWindow::keyBindingsChanged, this, &SkritaWorkspace::checkShortcut);
    connect(KisInputProfileManager::instance(), &KisInputProfileManager::currentProfileChanged,
            this, &SkritaWorkspace::checkShortcut);
    checkShortcut();
    updateDocument();
    // Recover a saved normal layout first if a previous process exited in Skrita.
    QScopedPointer<QSettings> cfg(settings(nullptr));
    if (cfg->value(m_normalKey + "/active", false).toBool()) {
        loadNormal();
        makeNormalReachable();
    }
    enterWorkspace();
    SkritaLagoonHooks hooks;
    if (auto *palette = createSkritaBrushPalette(this, viewManager())) {
        QPointer<QAction> action = palette->findChild<QAction *>(QStringLiteral("skrita_toggle_favourites"));
        if (action) hooks.favourites = [action] { if (action) action->trigger(); };
    }
    if (auto *layers = createSkritaLayers(this, viewManager())) {
        QPointer<QAction> action = layers->findChild<QAction *>(QStringLiteral("skrita_toggle_layers"));
        if (action) hooks.layers = [action] { if (action) action->trigger(); };
    }
    QPointer<SkritaColourPuck> colour = SkritaColourPuck::create(this, viewManager());
    if (colour) hooks.colour = [colour] { if (colour) colour->openSelector(); };
    if (auto *puck = registerSkritaBrushPuck(this, viewManager())) {
        QPointer<QAction> action = puck->findChild<QAction *>(QStringLiteral("skrita_toggle_brush_puck"));
        if (action) {
            hooks.brushControls = [action] { if (action) action->trigger(); };
            // registerOverlay has already toggled the brush puck for this window.
            connect(action, &QAction::triggered, this, [this, colour] {
                const auto brush = m_overlays.value(QStringLiteral("brush_puck")).widget;
                const auto id = QStringLiteral("colour_puck");
                auto it = m_overlays.find(id);
                if (!m_active || !colour || !brush || it == m_overlays.end() || !it->widget) return;
                it->visible = !brush->isHidden();
                if (!it->visible) colour->cancel();
                it->widget->setVisible(it->visible);
                saveOverlay(id);
            });
        }
    }
    registerSkritaLagoon(this, viewManager(), hooks);
}

QAction *SkritaWorkspace::nativeAction(const char *id) const
{
    if (!viewManager()) return nullptr;
    return viewManager()->actionCollection()->action(QString::fromLatin1(id));
}

void SkritaWorkspace::addNativeAction(const char *id)
{
    if (auto action = nativeAction(id)) {
        m_toolbar->addAction(action);
        const QHash<QString, QString> icons = {
            {QStringLiteral("file_export_file"), QStringLiteral("document-export")},
            {QStringLiteral("edit_undo"), QStringLiteral("edit-undo")},
            {QStringLiteral("edit_redo"), QStringLiteral("edit-redo")},
            {QStringLiteral("KritaShape/KisToolBrush"), QStringLiteral("krita_tool_freehand")},
            {QStringLiteral("erase_action"), QStringLiteral("draw-eraser")},
            {QStringLiteral("mirror_canvas"), QStringLiteral("mirror-view")}
        };
        setToolbarIcon(qobject_cast<QToolButton *>(m_toolbar->widgetForAction(action)), action,
                       icons.value(QString::fromLatin1(id)));
    }
    else qWarning() << "Skrita: native action unavailable:" << id;
}

void SkritaWorkspace::checkShortcut()
{
    if (!m_toggle || m_settingShortcut) return;
    m_settingShortcut = true;
    const QKeySequence proposed(Qt::CTRL | Qt::SHIFT | Qt::Key_F12);
    const KConfigGroup shortcuts(KSharedConfig::openConfig(QStringLiteral("kritashortcutsrc")), QStringLiteral("Shortcuts"));
    const QString configured = shortcuts.readEntry("skrita_toggle_workspace", proposed.toString());
    const auto requested = configured == QStringLiteral("none") ? QList<QKeySequence>() : QKeySequence::listFromString(configured);
    QList<QKeySequence> available;
    bool anyConflict = false;
    for (const auto &wanted : requested) {
        if (wanted.isEmpty()) continue;
        bool conflict = false;
        for (auto action : m_window->findChildren<QAction *>()) {
            if (action == m_toggle) continue;
            for (const auto &key : action->shortcuts()) {
                if (!key.isEmpty() && (key.matches(wanted) != QKeySequence::NoMatch || wanted.matches(key) != QKeySequence::NoMatch)) conflict = true;
            }
        }
        if (auto profile = KisInputProfileManager::instance()->currentProfile()) {
            for (auto shortcut : profile->allShortcuts()) {
                // Conservatively reserve any canvas gesture using the same main key.
                for (auto key : shortcut->keys()) {
                    if ((wanted[0] & ~Qt::KeyboardModifierMask) == key) conflict = true;
                }
            }
        }
        if (!conflict) available.append(wanted);
        anyConflict |= conflict;
    }
    m_toggle->setShortcuts(available);
    m_toggle->setToolTip(anyConflict ? i18n("Recovery shortcut conflicts with an existing binding. Use Restore normal workspace in the File or View menu.") : i18n("Switch between Skrita and your normal workspace"));
    if (anyConflict) qWarning() << "Skrita: recovery shortcut conflict; menu recovery remains available";
    m_settingShortcut = false;
}

QWidget *SkritaWorkspace::overlayParent() const
{
    return m_window ? m_window->centralWidget() : nullptr;
}

KisDocument *SkritaWorkspace::activeDocument() const
{
    return m_window && viewManager() ? viewManager()->document() : nullptr;
}

void SkritaWorkspace::updateDocument()
{
    Q_EMIT cancelInteractions();
    disconnect(m_modifiedConnection);
    auto updateTitle = [this]() {
        auto doc = activeDocument();
        if (m_title) {
            const QString text = doc ? doc->caption() + (doc->isModified() ? QStringLiteral(" *") : QString()) : i18n("No document");
            m_title->setText(text);
            m_title->setToolTip(text);
            m_title->setAccessibleName(text);
        }
    };
    if (auto doc = activeDocument()) {
        m_modifiedConnection = connect(doc, &KisDocument::modified, this, updateTitle);
    }
    updateTitle();
    Q_EMIT documentContextChanged();
}

void SkritaWorkspace::exitCanvasOnly()
{
    if (auto action = nativeAction("view_show_canvas_only")) {
        if (action->isChecked()) action->trigger();
    }
}

bool SkritaWorkspace::saveNormal()
{
    QScopedPointer<QSettings> cfg(settings(nullptr));
    cfg->beginGroup(m_normalKey);
    cfg->setValue("state", m_window->saveState());
    cfg->setValue("menu", !m_window->menuBar()->isHidden());
    cfg->setValue("status", !m_window->statusBar()->isHidden());
    cfg->setValue("workspace", KisConfig(true).readEntry<QString>("CurrentWorkspace", "Default"));
    cfg->setValue("active", true);
    cfg->sync();
    return cfg->status() == QSettings::NoError;
}

bool SkritaWorkspace::loadNormal()
{
    QScopedPointer<QSettings> cfg(settings(nullptr));
    cfg->beginGroup(m_normalKey);
    const QByteArray state = cfg->value("state").toByteArray();
    const bool snapshotValid = !state.isEmpty() && m_window->restoreWorkspaceState(state);
    bool ok = snapshotValid;
    if (!ok) {
        auto fallback = KisResourceServerProvider::instance()->workspaceServer()->resource("", "", "Default");
        // Recovery needs only layout data. The full native workspace loader
        // also broadcasts workspace resource preferences to the active view.
        if (fallback) ok = m_window->restoreWorkspaceState(fallback->dockerState());
    }
    m_window->menuBar()->setVisible(cfg->value("menu", true).toBool());
    m_window->statusBar()->setVisible(cfg->value("status", true).toBool());
    if (!snapshotValid) makeNormalReachable();
    cfg->setValue("active", false);
    cfg->sync();
    return ok;
}

void SkritaWorkspace::makeNormalReachable()
{
    m_window->menuBar()->show();
    // If a missing/corrupt snapshot hides all toolbars, expose native ones.
    bool visible = false;
    for (auto bar : m_window->findChildren<QToolBar *>()) if (bar != m_toolbar && !bar->isHidden()) visible = true;
    if (!visible) for (auto bar : m_window->findChildren<QToolBar *>()) if (bar != m_toolbar) bar->show();
}

void SkritaWorkspace::enterWorkspace()
{
    if (m_active || !m_window || !m_initialized || !activeDocument()) return;
    if (QApplication::activeModalWidget()) return;
    QScopedValueRollback<bool> changing(m_changingWorkspace, true);
    Q_EMIT cancelInteractions();
    exitCanvasOnly();
    if (!saveNormal()) {
        qWarning() << "Skrita: cannot persist recovery snapshot; leaving normal workspace visible";
        m_toggle->setChecked(false);
        return;
    }
    m_normalAutoSave = m_window->autoSaveSettings();
    if (m_normalAutoSave) {
        m_normalAutoSaveGroup = m_window->autoSaveConfigGroup();
        // Flush the normal state before hiding chrome. Other windows use this
        // native group during construction, including while Skrita is active.
        m_window->saveMainWindowSettings(m_normalAutoSaveGroup);
    }
    m_window->resetAutoSaveSettings();
    m_active = true;
    m_toggle->setChecked(true);
    m_restore->setEnabled(true);
    m_reset->setEnabled(true);
    refreshWorkspace();
    showOverlays();
    Q_EMIT workspaceActiveChanged(true);
}

void SkritaWorkspace::queueWorkspaceRefresh()
{
    if (!m_active || m_changingWorkspace || m_refreshQueued) return;
    m_refreshQueued = true;
    // Reconcile after the native signal/event handler completes. This is an
    // event-ordering boundary, not a timer or an elapsed-time assumption.
    QMetaObject::invokeMethod(this, [this] {
        m_refreshQueued = false;
        refreshWorkspace();
    }, Qt::QueuedConnection);
}

void SkritaWorkspace::refreshWorkspace()
{
    if (!m_active || !m_window) return;
    QScopedValueRollback<bool> changing(m_changingWorkspace, true);
    // Native document/page transitions can enable autosave again. Never let
    // their pending save publish the simplified state as normal window chrome.
    m_window->resetAutoSaveSettings();
    for (auto dock : m_window->findChildren<QDockWidget *>()) dock->hide();
    for (auto bar : m_window->findChildren<QToolBar *>()) if (bar != m_toolbar) bar->hide();
    m_window->menuBar()->hide();
    m_window->statusBar()->hide();
    m_toolbar->show();
    // Do not reload saved placement or recapture normal state on view changes.
    // QStackedWidget raises its current page; child overlays must be above it.
    raiseOverlays();
    clampOverlays();
}

void SkritaWorkspace::raiseOverlays()
{
    // Registration order is stable: palettes behind the pucks and lagoon.
    // QHash iteration order must never decide which overlay gets pointer hits.
    for (const auto &id : m_overlayOrder) {
        const auto widget = m_overlays.value(id).widget;
        if (widget && !widget->isHidden()) widget->raise();
    }
}

void SkritaWorkspace::toggleWorkspace()
{
    if (m_active) restoreNormalWorkspace(); else enterWorkspace();
}

void SkritaWorkspace::restoreNormalWorkspace()
{
    if (!m_active || !m_window) return;
    if (QApplication::activeModalWidget()) { m_pendingRecovery = true; return; }
    m_pendingRecovery = false;
    QScopedValueRollback<bool> changing(m_changingWorkspace, true);
    Q_EMIT cancelInteractions();
    for (auto it = m_overlays.begin(); it != m_overlays.end(); ++it) {
        saveOverlay(it.key());
        if (it->widget) it->widget->hide();
    }
    exitCanvasOnly();
    m_active = false;
    if (m_normalAutoSave) {
        // This API also applies the shared native group. Do that before the
        // per-window snapshot so windows with different layouts stay distinct.
        m_window->setAutoSaveSettings(m_normalAutoSaveGroup, false);
    }
    const bool restored = loadNormal();
    m_toolbar->hide();
    if (!restored) makeNormalReachable();
    m_toggle->setChecked(false);
    m_restore->setEnabled(false);
    m_reset->setEnabled(false);
    Q_EMIT workspaceActiveChanged(false);
}

bool SkritaWorkspace::registerOverlay(const QString &id, QWidget *widget, const QRect &defaults, QAction *toggle)
{
    if (!m_initialized || id.isEmpty() || !widget || m_overlays.contains(id) || !defaults.isValid()) return false;
    widget->setParent(overlayParent(), Qt::Widget);
    widget->setObjectName(QStringLiteral("skrita_overlay_") + id);
    m_overlays.insert(id, Overlay{widget, defaults, true});
    m_overlayOrder.append(id);
    if (toggle) {
        m_toolbar->insertAction(m_toolbar->findChild<QAction *>(QStringLiteral("skrita_component_anchor")), toggle);
        auto button = qobject_cast<QToolButton *>(m_toolbar->widgetForAction(toggle));
        if (button) {
            button->setMinimumSize(44, 44);
            button->setFocusPolicy(Qt::TabFocus);
            const QString icon = id == QStringLiteral("layers") ? QStringLiteral("duplicatelayer") :
                                 id == QStringLiteral("favourites") ? QStringLiteral("brush_preset_1") :
                                 QStringLiteral("paintop_settings_01");
            setToolbarIcon(button, toggle, icon);
        }
        connect(toggle, &QAction::triggered, this, [this, id](bool) {
            auto &overlay = m_overlays[id];
            if (!m_active || !overlay.widget) return;
            overlay.visible = overlay.widget->isHidden();
            overlay.widget->setVisible(overlay.visible);
            overlay.widget->raise();
            clampOverlays();
            saveOverlay(id);
        });
    }
    showOverlays();
    return true;
}

void SkritaWorkspace::saveOverlay(const QString &id)
{
    auto it = m_overlays.find(id);
    if (!m_active || it == m_overlays.end() || !it->widget) return;
    QScopedPointer<QSettings> cfg(settings(nullptr));
    cfg->setValue("overlays/" + id + "/geometry", it->widget->geometry());
    cfg->setValue("overlays/" + id + "/visible", !it->widget->isHidden());
}

void SkritaWorkspace::showOverlays()
{
    QScopedPointer<QSettings> cfg(settings(nullptr));
    for (auto it = m_overlays.begin(); it != m_overlays.end(); ++it) {
        if (!it->widget) continue;
        const int width = overlayParent()->width();
        const bool layers = it.key() == QStringLiteral("layers");
        const bool favourites = it.key() == QStringLiteral("favourites");
        QRect initial = it->defaults;
        if (layers) {
            initial.setWidth(width < 1100 ? 200 : 232);
            initial.moveLeft(qMax(0, width - initial.width() - 16));
        }
        it->widget->setGeometry(cfg->value("overlays/" + it.key() + "/geometry", initial).toRect());
        const bool visible = (!layers || width >= 1100) && (!favourites || width >= 900);
        it->visible = cfg->value("overlays/" + it.key() + "/visible", visible).toBool();
        it->widget->setVisible(m_active && it->visible);
        it->widget->raise();
    }
    raiseOverlays();
    clampOverlays();
}

void SkritaWorkspace::clampOverlays()
{
    if (!overlayParent()) return;
    const QRect bounds = overlayParent()->rect();
    for (const auto &overlay : m_overlays) {
        if (!overlay.widget) continue;
        QSize size = overlay.widget->size().boundedTo(bounds.size());
        if (overlay.widget->objectName() == QStringLiteral("skrita_overlay_layers")) {
            size.setWidth(qMin(bounds.width(), bounds.width() < 1100 ? 200 : 232));
        }
        QPoint position(qBound(0, overlay.widget->x(), qMax(0, bounds.width() - size.width())),
                        qBound(0, overlay.widget->y(), qMax(0, bounds.height() - size.height())));
        overlay.widget->setGeometry(QRect(position, size));
    }
}

void SkritaWorkspace::resetLayout()
{
    if (!m_active) return;
    Q_EMIT cancelInteractions();
    QScopedPointer<QSettings> cfg(settings(nullptr));
    cfg->remove("overlays");
    showOverlays();
    Q_EMIT layoutReset();
}

bool SkritaWorkspace::eventFilter(QObject *watched, QEvent *event)
{
    if (m_active && (event->type() == QEvent::ApplicationDeactivate ||
                    (watched == m_window && event->type() == QEvent::WindowDeactivate))) Q_EMIT cancelInteractions();
    if (m_active && !m_changingWorkspace) {
        auto widget = qobject_cast<QWidget *>(watched);
        if (widget && (widget->window() == m_window || widget->parentWidget() == m_window) &&
            ((event->type() == QEvent::Show &&
              (qobject_cast<QDockWidget *>(widget) || qobject_cast<QToolBar *>(widget) ||
               qobject_cast<QMenuBar *>(widget) || qobject_cast<QStatusBar *>(widget))) ||
             (event->type() == QEvent::ZOrderChange && widget->parentWidget() == overlayParent() &&
              !widget->objectName().startsWith(QStringLiteral("skrita_overlay_"))))) {
            queueWorkspaceRefresh();
        }
    }
    if (m_active && watched == overlayParent() && event->type() == QEvent::Resize) {
        Q_EMIT cancelInteractions();
        clampOverlays();
    }
    if (m_active && watched == m_window && event->type() == QEvent::ScreenChangeInternal) {
        Q_EMIT cancelInteractions();
        QTimer::singleShot(0, this, &SkritaWorkspace::clampOverlays);
    }
    if (m_pendingRecovery && !QApplication::activeModalWidget()) {
        QTimer::singleShot(0, this, &SkritaWorkspace::restoreNormalWorkspace);
    }
    // A last document's Close event precedes the native welcome-page layout
    // save; viewChanged can arrive only when the view is destroyed, too late.
    if (m_active && event->type() == QEvent::Close) {
        auto widget = qobject_cast<QWidget *>(watched);
        if (widget && m_window && m_window->isAncestorOf(widget) &&
            (qobject_cast<QMdiSubWindow *>(widget) || qobject_cast<KisView *>(widget)) &&
            m_window->viewCount() <= 1) {
            restoreNormalWorkspace();
        }
    }
    // Restore before KisMainWindow serializes its layout on close.
    if (watched == m_window && event->type() == QEvent::Close) restoreNormalWorkspace();
    return KisActionPlugin::eventFilter(watched, event);
}

#include "SkritaWorkspace.moc"
