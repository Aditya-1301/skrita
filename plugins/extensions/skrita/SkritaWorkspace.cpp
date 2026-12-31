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
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QSettings>
#include <QStatusBar>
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
    connect(m_window, &KisMainWindow::guiLoadingFinished, this, &SkritaWorkspace::initialize);
    // The plugin may be loaded after the GUI's loading signal.
    QTimer::singleShot(0, this, &SkritaWorkspace::initialize);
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
    m_toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_window->addToolBar(Qt::TopToolBarArea, m_toolbar);
    auto file = new QToolButton(m_toolbar);
    file->setText(i18n("File"));
    file->setAccessibleName(i18n("File"));
    file->setPopupMode(QToolButton::InstantPopup);
    auto menu = new QMenu(file);
    for (const char *id : {"file_new", "file_open", "file_save", "file_save_as", "file_export_file"}) {
        if (auto action = nativeAction(id)) menu->addAction(action);
    }
    menu->addSeparator();
    menu->addAction(m_restore);
    file->setMenu(menu);
    m_toolbar->addWidget(file);
    // Native export opens Krita's format chooser (including PNG) and keeps
    // document conversion, options, error handling and save state upstream.
    addNativeAction("file_export_file");
    for (const char *id : {"edit_undo", "edit_redo", "KritaShape/KisToolBrush", "erase_action", "mirror_canvas"}) addNativeAction(id);
    m_toolbar->addSeparator();
    m_toolbar->addAction(m_reset);
    m_toolbar->addAction(m_restore);
    if (auto button = qobject_cast<QToolButton *>(m_toolbar->widgetForAction(m_restore))) {
        button->setText(i18n("Advanced workspace"));
        button->setAccessibleName(i18n("Advanced workspace: restore normal Krita workspace"));
    }
    m_title = new QLabel(m_toolbar);
    m_title->setMaximumWidth(220);
    m_title->setTextInteractionFlags(Qt::NoTextInteraction);
    m_toolbar->addWidget(m_title);
    for (auto button : m_toolbar->findChildren<QToolButton *>()) {
        button->setMinimumSize(44, 44);
        button->setFocusPolicy(Qt::TabFocus); // Keyboard reachable, mouse keeps canvas focus.
    }
    m_toolbar->hide();
    m_window->installEventFilter(this);
    overlayParent()->installEventFilter(this);
    qApp->installEventFilter(this);
    connect(m_window, &KisMainWindow::activeViewChanged, this, &SkritaWorkspace::updateDocument);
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
    if (auto action = nativeAction(id)) m_toolbar->addAction(action);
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
    return m_window && m_window->activeView() ? m_window->activeView()->document() : nullptr;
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
        if (fallback) ok = m_window->restoreWorkspace(fallback);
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
    if (m_active || !m_window || !m_initialized) return;
    if (QApplication::activeModalWidget()) return;
    Q_EMIT cancelInteractions();
    exitCanvasOnly();
    if (!saveNormal()) {
        qWarning() << "Skrita: cannot persist recovery snapshot; leaving normal workspace visible";
        m_toggle->setChecked(false);
        return;
    }
    for (auto dock : m_window->findChildren<QDockWidget *>()) dock->hide();
    for (auto bar : m_window->findChildren<QToolBar *>()) bar->hide();
    m_window->menuBar()->hide();
    m_window->statusBar()->hide();
    m_active = true;
    m_toggle->setChecked(true);
    m_restore->setEnabled(true);
    m_reset->setEnabled(true);
    m_toolbar->show();
    showOverlays();
    Q_EMIT workspaceActiveChanged(true);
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
    Q_EMIT cancelInteractions();
    for (auto it = m_overlays.begin(); it != m_overlays.end(); ++it) {
        saveOverlay(it.key());
        if (it->widget) it->widget->hide();
    }
    exitCanvasOnly();
    m_active = false;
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
    if (toggle) {
        m_toolbar->insertAction(m_reset, toggle);
        connect(toggle, &QAction::triggered, this, [this, id](bool) {
            auto &overlay = m_overlays[id];
            if (!m_active || !overlay.widget) return;
            overlay.visible = overlay.widget->isHidden();
            overlay.widget->setVisible(overlay.visible);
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
    // Restore before KisMainWindow serializes its layout on close.
    if (watched == m_window && event->type() == QEvent::Close) restoreNormalWorkspace();
    return KisActionPlugin::eventFilter(watched, event);
}

#include "SkritaWorkspace.moc"
