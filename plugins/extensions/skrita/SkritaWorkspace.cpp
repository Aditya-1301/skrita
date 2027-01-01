// SPDX-License-Identifier: GPL-2.0-or-later
#include "SkritaWorkspace.h"
#include "CanvasTools.h"
#include "FloatingPanel.h"
#include "DocumentTools.h"
#include "NewDrawing.h"
#include "PenPressure.h"
#include "brushes/SkritaBrushPalette.h"
#include "brushpuck/BrushPuck.h"
#include "brushproperties/BrushProperties.h"
#include "lagoon/Lagoon.h"
#include "layers/SkritaLayers.h"
#include "colourpuck/SkritaColourPuck.h"

#include <QApplication>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPalette>
#include <QPushButton>
#include <QScopedPointer>
#include <QSet>
#include <KConfigGroup>
#include <KSharedConfig>
#include <KisPart.h>
#include <QDockWidget>
#include <QEvent>
#include <QFile>
#include <QLabel>
#include <QShortcut>
#include <QMenu>
#include <QWidgetAction>
#include <QSlider>
#include <KoToolBase.h>
#include <KoGroupButton.h>
#include <KisOptionButtonStrip.h>
#include <KisOptionCollectionWidget.h>
#include <kis_slider_spin_box.h>
#include <canvas/kis_canvas2.h>
#include <kis_canvas_resource_provider.h>
#include <QMenuBar>
#include <QMdiSubWindow>
#include <QMdiArea>
#include <QTabBar>
#include <QHelpEvent>
#include <QToolTip>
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
    // changing the shared action's icon in menus or other native command consumers.
    QObject::connect(action, &QAction::changed, button, [button, icon] { button->setIcon(icon); });
}

// Use the fill tool's live controls so the next tap uses the new settings
// without recreating the tool or opening the native options docker.
void setupFill(QToolButton *button, QAction *action, KisViewManager *view)
{
    auto menu = new QMenu(button);
    button->setMenu(menu);
    button->setPopupMode(QToolButton::MenuButtonPopup);
    button->setObjectName(QStringLiteral("skrita_fill"));
    button->setAccessibleName(i18n("Flood Fill"));
    button->setStyleSheet(QStringLiteral(
        "QToolButton::menu-button { width: 20px; background: #e4e6e7; border: 0; border-left: 1px solid #b9bec2; }"
        "QToolButton::menu-button:hover { background: #c8e3fa; }"));
    menu->setStyleSheet(QStringLiteral(
        "QMenu, QMenu QLabel { color: #45484a; background: #f1f1f1; }"
        "QMenu::item { min-height: 32px; padding: 4px 28px; }"
        "QMenu::item:selected { background: #c8e3fa; color: #123f69; }"));
    auto row = new QWidget(menu);
    auto layout = new QVBoxLayout(row);
    auto label = new QLabel(row);
    auto slider = new QSlider(Qt::Horizontal, row);
    slider->setObjectName(QStringLiteral("skrita_fill_tolerance"));
    slider->setAccessibleName(i18n("Fill tolerance"));
    slider->setMinimumSize(200, 36);
    layout->addWidget(label);
    layout->addWidget(slider);
    auto tolerance = new QWidgetAction(menu);
    tolerance->setDefaultWidget(row);
    menu->addAction(tolerance);
    auto sample = menu->addAction(i18n("Sample all layers"));
    sample->setObjectName(QStringLiteral("skrita_fill_all_layers"));
    sample->setCheckable(true);
    auto sync = [button, view] {
        button->setText(i18n("Fill"));
        button->setToolTip(i18n("Fill a connected area with the foreground colour. Open the arrow for tolerance and layer sampling."));
        button->setCheckable(true);
        button->setChecked(view->toolManager()->activeToolId() == QStringLiteral("KritaFill/KisToolFill"));
    };
    sync();
    QObject::connect(action, &QAction::changed, button, sync);
    QObject::connect(view->toolManager(), &KoToolManager::changedTool, button, sync);
    QObject::connect(action, &QAction::triggered, button, [view] {
        if (view->canvasBase()) view->canvasResourceProvider()->setEraserMode(false);
    });
    auto connections = QSharedPointer<QList<QMetaObject::Connection>>::create();
    QObject::connect(menu, &QMenu::aboutToShow, button, [=] {
        for (const auto &connection : *connections) QObject::disconnect(connection);
        connections->clear();
        if (!button->isChecked()) action->trigger();
        slider->setEnabled(false);
        sample->setEnabled(false);
        label->setText(i18n("Tolerance"));
        if (!view->canvasBase() || !button->isChecked()) return;
        auto tool = view->toolManager()->toolById(view->canvasBase(), QStringLiteral("KritaFill/KisToolFill"));
        if (!tool) return;
        for (auto widget : tool->optionWidgets()) {
            auto options = qobject_cast<KisOptionCollectionWidget *>(widget.data());
            if (!options) continue;
            using Section = KisOptionCollectionWidgetWithHeader;
            auto extent = options->widgetAs<Section *>("sectionRegionExtent");
            auto reference = options->widgetAs<Section *>("sectionReference");
            auto threshold = extent ? extent->widgetAs<KisSliderSpinBox *>("sliderThreshold") : nullptr;
            auto strip = reference ? reference->primaryWidgetAs<KisOptionButtonStrip *>() : nullptr;
            if (threshold) {
                slider->setRange(threshold->minimum(), threshold->maximum());
                slider->setValue(threshold->value());
                label->setText(i18n("Tolerance: %1", slider->value()));
                slider->setEnabled(true);
                *connections << QObject::connect(slider, &QSlider::valueChanged, threshold, [threshold, label](int value) {
                    threshold->setValue(value);
                    label->setText(i18n("Tolerance: %1", value));
                });
            }
            if (strip && strip->buttons().size() >= 2) {
                sample->setChecked(strip->button(1)->isChecked());
                sample->setEnabled(true);
                *connections << QObject::connect(sample, &QAction::triggered, strip, [strip](bool all) {
                    strip->button(all ? 1 : 0)->setChecked(true);
                });
            }
        }
    });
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
    // First Show follows construction/XMLGUI even for a window with no views.
    // A queued callback is not a readiness barrier: native startup nests loops.
    m_window->installEventFilter(this);
    connect(m_window, &KisMainWindow::guiLoadingFinished, this, [this] {
        initialize();
        updateDocument();
        queueWorkspaceRefresh();
    });
}

SkritaWorkspace::~SkritaWorkspace()
{
    Q_EMIT cancelInteractions();
    // Only retained config data is touched during teardown, never the window.
    preserveNativeSettings();
}

void SkritaWorkspace::initialize()
{
    if (m_initialized || !m_window || !m_window->centralWidget()) return;
    m_initialized = true;
    QGuiApplication::setDesktopFileName(QStringLiteral("skrita"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Skrita"));
    m_window->setWindowIcon(QIcon(QStringLiteral(":/skrita/skrita.svg")));
    m_window->setProperty("skrita_document_presentation", true);
    const auto presentView = [this](KisView *view) {
        if (view && view->mainWindow() == m_window) SkritaDocumentTools::installViewPresentation(view);
    };
    connect(KisPart::instance(), &KisPart::sigViewAdded, this, presentView);
    for (const auto &view : KisPart::instance()->views()) presentView(view);
    connect(m_window, &QWidget::windowTitleChanged, this, [this] { updateDocumentTitle(); });
    connect(KisConfigNotifier::instance(), &KisConfigNotifier::configChanged, this, [this] { updateDocumentTitle(); });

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
    m_reset = makeAction("skrita_reset_layout", i18n("Reset Skrita layout"));
    connect(m_reset, &QAction::triggered, this, &SkritaWorkspace::resetLayout);

    // Add to the existing View menu; no replacement XMLGUI or core edits.
    for (QAction *entry : m_window->menuBar()->actions()) {
        if (entry->menu() && entry->menu()->objectName() == QStringLiteral("view")) {
            entry->menu()->addSeparator();
            entry->menu()->addAction(m_reset);
        }
    }
    // Keep File and Window reachable even with every drawing control hidden.
    m_menuStrip = new QToolBar(i18n("Menu bar"), m_window);
    m_menuStrip->setObjectName(QStringLiteral("skrita_menu_bar"));
    m_menuStrip->setMovable(false);
    m_menuStrip->setFloatable(false);
    m_menuStrip->setStyleSheet(QStringLiteral(
        "QToolBar#skrita_menu_bar { background:#f1f1f1; border:0; }"
        "QToolBar#skrita_menu_bar QToolButton { color:#343434; padding:0 10px; background:transparent; border:0; }"
        "QToolBar#skrita_menu_bar QToolButton:hover, QToolBar#skrita_menu_bar QToolButton:pressed { background:#c8e3fa; }"
        "QToolBar#skrita_menu_bar QToolButton::menu-indicator { image:none; }"));
    m_window->addToolBar(Qt::TopToolBarArea, m_menuStrip);
    // Only the menu strip participates in the main window layout.
    m_toolbarPanel = new QWidget(overlayParent());
    m_toolbarPanel->setObjectName(QStringLiteral("skrita_overlay_toolbar"));
    m_toolbarPanel->setStyleSheet(QStringLiteral(
        "QWidget#skrita_overlay_toolbar { background:#f1f1f1; border:1px solid #bcbcbc; }"
        "QToolButton#skrita_close_toolbar:hover { background:#dedede; }"));
    m_toolbarPanel->setAttribute(Qt::WA_StyledBackground);
    auto row = new QHBoxLayout(m_toolbarPanel);
    row->setContentsMargins(1, 1, 1, 1);
    row->setSpacing(0);
    m_toolbarGrip = new Skrita::PanelGrip(this, m_toolbarPanel, "toolbar", i18n("Move toolbar"));
    row->addWidget(m_toolbarGrip);
    m_toolbar = new QToolBar(i18n("Skrita"), m_toolbarPanel);
    m_toolbar->setObjectName(QStringLiteral("skrita_compact_toolbar"));
    m_toolbar->setMovable(false);
    m_toolbar->setFloatable(false);
    m_toolbar->setMinimumHeight(48);
    m_toolbar->setIconSize(QSize(24, 24));
    m_toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    // Style this toolbar only: keep Krita's canvas and native theme untouched.
    m_toolbar->setStyleSheet(QStringLiteral(
        "QToolBar#skrita_compact_toolbar { background: #f1f1f1; color: #505050; border: 0; spacing: 2px; }"
        "QToolBar#skrita_compact_toolbar QLabel { color: #505050; }"
        "QToolBar#skrita_compact_toolbar QToolButton { color: #505050; background: transparent; border: 1px solid transparent; border-radius:0px; }"
        "QToolBar#skrita_compact_toolbar QToolButton:hover { background: #ffffff; border-color: #c4c4c4; }"
        "QToolBar#skrita_compact_toolbar QToolButton:checked { background: #c8e3fa; color:#123f69; border-color:#598dbd; border-bottom:3px solid #216ba6; }"));
    row->addWidget(m_toolbar, 1);
    auto closeToolbar = Skrita::closeButton(m_toolbarPanel, "toolbar", i18n("Hide toolbar"));
    row->addWidget(closeToolbar, 0, Qt::AlignTop);
    // Reuse the native New action so Ctrl+N, File and the empty screen agree.
    if (auto action = nativeAction("file_new")) {
        if (disconnect(action, SIGNAL(triggered(bool)), m_window, SLOT(slotFileNew()))) {
            connect(action, &QAction::triggered, this, [this] { Skrita::newDrawing(m_window); });
        }
    }
    auto file = new QToolButton(m_menuStrip);
    file->setText(i18n("File"));
    file->setAccessibleName(i18n("File and workspace"));
    file->setToolTip(i18n("File and workspace"));
    file->setIcon(toolbarIcon(QStringLiteral("document-open")));
    file->setToolButtonStyle(Qt::ToolButtonTextOnly);
    file->setPopupMode(QToolButton::InstantPopup);
    auto menu = new QMenu(file);
    for (const char *id : {"file_new", "file_open", "file_save", "file_save_as", "file_export_file"}) {
        if (auto action = nativeAction(id)) menu->addAction(action);
    }
    menu->addSeparator();
    addSkritaDocumentTools(menu, viewManager());
    auto pressure = menu->addAction(i18n("Pen pressure…"));
    pressure->setObjectName(QStringLiteral("skrita_pen_pressure"));
    connect(pressure, &QAction::triggered, this, [this] { Skrita::configurePenPressure(m_window); });
    menu->addSeparator();
    m_reset->setIcon(koIcon("view-refresh"));
    menu->addAction(m_reset);
    file->setMenu(menu);
    auto windowButton = new QToolButton(m_menuStrip);
    windowButton->setObjectName(QStringLiteral("skrita_window_button"));
    windowButton->setText(i18n("Window"));
    windowButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    windowButton->setPopupMode(QToolButton::InstantPopup);
    auto windows = new QMenu(windowButton);
    windows->setObjectName(QStringLiteral("skrita_window_menu"));
    windowButton->setMenu(windows);
    for (auto button : {file, windowButton}) {
        button->setMinimumSize(44, 32);
        button->setFocusPolicy(Qt::TabFocus);
        m_menuStrip->addWidget(button);
    }
    m_toolbarToggle = windows->addAction(i18n("Toolbar"));
    m_toolbarToggle->setObjectName(QStringLiteral("skrita_show_toolbar"));
    m_toolbarToggle->setCheckable(true);
    connect(closeToolbar, &QToolButton::clicked, m_toolbarToggle, &QAction::trigger);
    QScopedPointer<QSettings> preferences(settings(nullptr));
    m_toolbarToggle->setChecked(preferences->value("overlays/toolbar/visible", true).toBool());
    connect(m_toolbarToggle, &QAction::triggered, this, [this](bool visible) {
        QScopedPointer<QSettings> cfg(settings(nullptr));
        cfg->setValue("overlays/toolbar/visible", visible);
        m_toolbarPanel->setVisible(visible);
        if (visible) { placeToolbar(); m_toolbarPanel->raise(); }
    });
    for (const char *id : {"edit_undo", "edit_redo", "KritaShape/KisToolBrush", "KritaFill/KisToolFill", "erase_action"}) addNativeAction(id);
    m_toolbar->addSeparator();
    addSkritaCanvasTools(m_toolbar, viewManager());
    // Keep a compact insertion point for component toggles.
    // Layout reset remains reachable in the File menu.
    m_toolbar->addSeparator()->setObjectName(QStringLiteral("skrita_component_anchor"));
    m_title = new QLabel(m_toolbar);
    m_title->setMaximumWidth(160);
    m_title->setTextInteractionFlags(Qt::NoTextInteraction);
    m_title->setMinimumWidth(0);
    m_toolbar->addWidget(m_title)->setObjectName(QStringLiteral("skrita_document_title"));
    for (auto button : m_toolbar->findChildren<QToolButton *>(QString(), Qt::FindDirectChildrenOnly)) {
        button->setMinimumSize(44, 44);
        button->setFocusPolicy(Qt::TabFocus); // Keyboard reachable, mouse keeps canvas focus.
    }
    m_toolbarPanel->hide();
    // Opaque empty surface covers the native welcome page without changing
    // its stack indices or native document lifecycle.
    m_emptyShell = new QWidget(overlayParent());
    m_emptyShell->setObjectName(QStringLiteral("skrita_empty_shell"));
    m_emptyShell->setAutoFillBackground(true);
    m_emptyShell->setStyleSheet(QStringLiteral(
        "QWidget#skrita_empty_shell { background: #f1f1f1; color: #505050; }"
        "QWidget#skrita_empty_shell QLabel { color: #505050; background: transparent; }"
        "QWidget#skrita_empty_shell QPushButton { background: #ffffff; color: #505050; border: 1px solid #bcbcbc; border-radius:0px; padding: 12px 24px; }"
        "QWidget#skrita_empty_shell QPushButton:hover { background: #e3edf7; }"));
    auto layout = new QVBoxLayout(m_emptyShell);
    layout->addStretch();
    auto heading = new QLabel(i18n("Skrita"), m_emptyShell);
    heading->setAlignment(Qt::AlignCenter);
    auto font = heading->font();
    font.setPointSize(28);
    heading->setFont(font);
    layout->addWidget(heading);
    auto subtitle = new QLabel(i18n("Create or open a drawing"), m_emptyShell);
    subtitle->setAlignment(Qt::AlignCenter);
    layout->addWidget(subtitle);
    auto commands = new QHBoxLayout;
    commands->addStretch();
    for (const char *id : {"file_new", "file_open"}) {
        if (auto action = nativeAction(id)) {
            const QString label = QString::fromLatin1(id) == QStringLiteral("file_new")
                ? i18n("New") : i18n("Open");
            auto button = new QPushButton(label, m_emptyShell);
            button->setEnabled(action->isEnabled());
            button->setToolTip(action->toolTip());
            connect(button, &QPushButton::clicked, action, &QAction::trigger);
            button->setAccessibleName(label);
            auto palette = button->palette();
            for (auto group : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
                palette.setColor(group, QPalette::ButtonText, QColor(QStringLiteral("#505050")));
                palette.setColor(group, QPalette::WindowText, QColor(QStringLiteral("#505050")));
            }
            button->setPalette(palette);
            // Local selector/palette also survive the default dark theme.
            button->setStyleSheet(QStringLiteral("QPushButton { color: #505050; background: #ffffff; border: 1px solid #bcbcbc; border-radius:0px; padding: 12px 24px; } QPushButton:hover { background: #e3edf7; }"));
            connect(action, &QAction::changed, button, [button, action] { button->setEnabled(action->isEnabled()); });
            button->setObjectName(QStringLiteral("skrita_empty_") + QString::fromLatin1(id));
            button->setMinimumSize(132, 48);
            button->setIcon(toolbarIcon(QString::fromLatin1(id) == QStringLiteral("file_new")
                ? QStringLiteral("document-new") : QStringLiteral("document-open")));
            commands->addWidget(button);
        }
    }
    commands->addStretch();
    layout->addLayout(commands);
    layout->addStretch();
    if (auto stack = qobject_cast<QStackedWidget *>(overlayParent())) {
        connect(stack, &QStackedWidget::currentChanged, this, [this] {
            refreshWorkspace();
            queueWorkspaceRefresh();
        });
    }
    // The application filter now covers the window and central widget too.
    m_window->removeEventFilter(this);
    qApp->installEventFilter(this);
    connect(m_window, &KisMainWindow::activeViewChanged, this, [this] {
        updateDocument();
        queueWorkspaceRefresh();
    });
    connect(viewManager(), &KisViewManager::viewChanged, this, [this] {
        updateDocument();
        refreshWorkspace();
        queueWorkspaceRefresh();
    });
    // A final notification after native view handlers also covers resource/model
    // readiness in components constructed before the first document opens.
    connect(viewManager(), &KisViewManager::viewChanged, this,
            &SkritaWorkspace::updateDocument, Qt::QueuedConnection);
    connect(m_window, &KisMainWindow::keyBindingsChanged, this, &SkritaWorkspace::checkShortcut);
    connect(KisInputProfileManager::instance(), &KisInputProfileManager::currentProfileChanged,
            this, &SkritaWorkspace::checkShortcut);
    checkShortcut();
    updateDocument();
    enterWorkspace();
    registerSkritaBrushProperties(this, viewManager());
    m_toolbar->insertWidget(m_toolbar->findChild<QAction *>(QStringLiteral("skrita_component_anchor")),
                            createSkritaCurrentBrushIndicator(this, viewManager(), m_toolbar));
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
            if (auto button = qobject_cast<QToolButton *>(m_toolbar->widgetForAction(action))) {
                auto menu = new QMenu(button);
                button->setMenu(menu);
                button->setPopupMode(QToolButton::MenuButtonPopup);
                for (const auto &id : {QStringLiteral("brush_puck"), QStringLiteral("colour_puck")}) {
                    if (!m_overlays.value(id).widget) continue;
                    auto item = menu->addAction(id == QStringLiteral("brush_puck")
                        ? i18n("Brush puck") : i18n("Colour puck"));
                    item->setObjectName(QStringLiteral("skrita_show_") + id);
                    item->setCheckable(true);
                    connect(menu, &QMenu::aboutToShow, this, [this, item, id] {
                        const auto widget = m_overlays.value(id).widget;
                        item->setChecked(widget && !widget->isHidden());
                    });
                    connect(item, &QAction::triggered, this, [this, id] {
                        const auto widget = m_overlays.value(id).widget;
                        if (!m_active || !activeDocument() || !widget) return;
                        const bool show = widget->isHidden();
                        widget->setVisible(show);
                        saveOverlay(id);
                        clampOverlays();
                        raiseOverlays();
                    });
                }
            }
        }
    }
    registerSkritaLagoon(this, viewManager(), hooks);

    setupWindowMenu(windows, colour);
    fitToolbar();
    updateDocument();
}

void SkritaWorkspace::setupWindowMenu(QMenu *windows, SkritaColourPuck *colour)
{
    auto bindPanel = [this, windows](QWidget *panel, QAction *action) {
        if (!panel || !action) return;
        if (!windows->actions().contains(action)) windows->addAction(action);
        action->setCheckable(true);
        m_panelActions.insert(panel, action);
        const bool lagoon = panel->objectName() == QStringLiteral("skrita_overlay_lagoon");
        if (lagoon || panel->objectName().endsWith(QStringLiteral("_puck"))) {
            const QString id = panel->objectName().mid(QStringLiteral("skrita_overlay_").size());
            auto close = Skrita::closeButton(panel, id, i18n("Hide %1", action->text()), lagoon ? 22 : 24);
            close->move(lagoon ? 50 : 84, 0);
            close->setStyleSheet(QStringLiteral("QToolButton { background:#eeeeed; border:1px solid #bcbcbc; border-radius:10px; } QToolButton:hover { background:white; }"));
            connect(close, &QToolButton::clicked, action, &QAction::trigger);
            close->show();
        }
        connect(action, &QAction::triggered, this, &SkritaWorkspace::syncOverlayToggles);
        connect(panel, &QObject::destroyed, this, [this, panel] { m_panelActions.remove(panel); });
    };
    const QString lagoonId = QStringLiteral("lagoon");
    auto lagoonAction = new QAction(i18n("Lagoon"), windows);
    lagoonAction->setObjectName(QStringLiteral("skrita_show_lagoon"));
    connect(lagoonAction, &QAction::triggered, this, [this, lagoonId](bool show) {
        auto widget = m_overlays.value(lagoonId).widget;
        if (!widget || !m_showingDocument) return;
        widget->setVisible(show);
        saveOverlay(lagoonId);
        raiseOverlays();
    });
    bindPanel(m_overlays.value(lagoonId).widget, lagoonAction);
    windows->addSeparator();
    for (const auto &id : {QStringLiteral("favourites"), QStringLiteral("layers")}) {
        const auto overlay = m_overlays.value(id);
        bindPanel(overlay.widget, overlay.toggle);
    }
    for (const auto &id : {QStringLiteral("brush_puck"), QStringLiteral("colour_puck")}) {
        bindPanel(m_overlays.value(id).widget, m_toolbar->findChild<QAction *>(QStringLiteral("skrita_show_") + id));
    }
    windows->addSeparator();
    auto library = windows->addAction(i18n("Brush Library"));
    library->setObjectName(QStringLiteral("skrita_show_brush_library"));
    auto libraryButton = overlayParent()->findChild<QToolButton *>(QStringLiteral("skrita_brush_library_button"));
    if (libraryButton) connect(library, &QAction::triggered, libraryButton, &QToolButton::click);
    bindPanel(overlayParent()->findChild<QWidget *>(QStringLiteral("skrita_overlay_brush_library")), library);
    auto properties = windows->addAction(i18n("Brush Properties"));
    properties->setObjectName(QStringLiteral("skrita_show_brush_properties"));
    auto editor = overlayParent()->findChild<QWidget *>(QStringLiteral("skrita_overlay_brush_properties"));
    if (editor) {
        auto open = editor->findChild<QAction *>(QStringLiteral("skrita_open_brush_properties"));
        auto close = editor->findChild<QToolButton *>(QStringLiteral("skrita_brush_properties_close"));
        connect(properties, &QAction::triggered, editor, [open, close](bool show) {
            if (show && open) open->trigger();
            if (!show && close) close->click();
        });
    }
    bindPanel(editor, properties);
    auto palette = windows->addAction(i18n("Colour Editor"));
    palette->setObjectName(QStringLiteral("skrita_show_colour_editor"));
    if (colour) connect(palette, &QAction::triggered, colour, [colour](bool show) {
        if (show) colour->openSelector();
        else colour->cancel();
    });
    bindPanel(overlayParent()->findChild<QWidget *>(QStringLiteral("skrita_colour_selector")), palette);
    windows->addSeparator();
    m_editorActions = {library, properties, palette};
    auto toggleUi = windows->addAction(i18n("Toggle UI"));
    toggleUi->setObjectName(QStringLiteral("skrita_toggle_ui"));
    connect(toggleUi, &QAction::triggered, this, [this, windows] {
        syncOverlayToggles();
        QStringList visible;
        for (auto action : windows->actions()) {
            if (action->isCheckable() && action->isChecked()) visible << action->objectName();
        }
        QScopedPointer<QSettings> cfg(settings(nullptr));
        const auto key = QStringLiteral("overlays/lastVisible");
        if (!visible.isEmpty()) cfg->setValue(key, visible);
        const auto restore = cfg->value(key, QStringList{m_toolbarToggle->objectName()}).toStringList();
        for (auto action : windows->actions()) {
            if (!action->isCheckable() || !action->isEnabled()) continue;
            const bool show = visible.isEmpty() && restore.contains(action->objectName());
            if (action->isChecked() != show) action->trigger();
        }
    });
    windows->addAction(m_reset);
    connect(windows, &QMenu::aboutToShow, this, &SkritaWorkspace::syncOverlayToggles);
    syncOverlayToggles();
}

void SkritaWorkspace::restoreEditors()
{
    if (!m_active || !m_showingDocument || !activeDocument()) return;
    QScopedPointer<QSettings> cfg(settings(nullptr));
    for (const auto &action : m_editorActions) {
        if (!action || action->isChecked() || !action->isEnabled()) continue;
        if (cfg->value("overlays/editors/" + action->objectName(), false).toBool())
            action->trigger();
    }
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
            {QStringLiteral("edit_undo"), QStringLiteral("edit-undo")},
            {QStringLiteral("edit_redo"), QStringLiteral("edit-redo")},
            {QStringLiteral("KritaShape/KisToolBrush"), QStringLiteral("krita_tool_freehand")},
            {QStringLiteral("KritaFill/KisToolFill"), QStringLiteral("krita_tool_color_fill")},
            {QStringLiteral("erase_action"), QStringLiteral("draw-eraser")}
        };
        setToolbarIcon(qobject_cast<QToolButton *>(m_toolbar->widgetForAction(action)), action,
                       icons.value(QString::fromLatin1(id)));
        if (QString::fromLatin1(id) == QStringLiteral("KritaFill/KisToolFill")) {
            if (auto button = qobject_cast<QToolButton *>(m_toolbar->widgetForAction(action)))
                setupFill(button, action, viewManager());
        }
        if (QString::fromLatin1(id) == QStringLiteral("KritaShape/KisToolBrush")) {
            auto button = qobject_cast<QToolButton *>(m_toolbar->widgetForAction(action));
            if (button) {
                button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
                const auto label = [this, button] {
                    button->setCheckable(true);
                    button->setChecked(viewManager() && viewManager()->toolManager()->activeToolId() == QStringLiteral("KritaShape/KisToolBrush"));
                    button->setText(i18n("Draw"));
                    button->setToolTip(i18n("Draw freehand with the current brush (B)"));
                };
                label();
                connect(action, &QAction::changed, button, label);
                connect(viewManager()->toolManager(), &KoToolManager::changedTool, button, label);
            }
        }
    }
    else qWarning() << "Skrita: native action unavailable:" << id;
}

void SkritaWorkspace::checkShortcut()
{
    if (!m_reset || m_settingShortcut) return;
    m_settingShortcut = true;
    const QKeySequence proposed(Qt::CTRL | Qt::SHIFT | Qt::Key_F12);
    const KConfigGroup shortcuts(KSharedConfig::openConfig(QStringLiteral("kritashortcutsrc")), QStringLiteral("Shortcuts"));
    const QString configured = shortcuts.readEntry("skrita_reset_layout", proposed.toString());
    const auto requested = configured == QStringLiteral("none") ? QList<QKeySequence>() : QKeySequence::listFromString(configured);
    QList<QKeySequence> available;
    bool anyConflict = false;
    for (const auto &wanted : requested) {
        if (wanted.isEmpty()) continue;
        bool conflict = false;
        for (auto action : m_window->findChildren<QAction *>()) {
            if (action == m_reset) continue;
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
    m_reset->setShortcuts(available);
    m_reset->setToolTip(anyConflict
        ? i18n("Reset shortcut conflicts with another binding. Use Reset Skrita layout in the File menu.")
        : i18n("Restore Skrita control positions without changing the document"));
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
    // Cancelling a preview on the old document is not an explicit dismissal.
    QScopedValueRollback<bool> changing(m_changingDocument, true);
    Q_EMIT cancelInteractions();
    for (const auto &connection : m_titleConnections) disconnect(connection);
    m_titleConnections.clear();
    auto updateTitle = [this] { updateDocumentTitle(); };
    if (auto doc = activeDocument()) {
        m_titleConnections << connect(doc, &KisDocument::modified, this, updateTitle)
            << connect(doc, &KisDocument::sigPathChanged, this, updateTitle)
            << connect(doc, &KisDocument::sigReadWriteChanged, this, updateTitle)
            << connect(doc, &KisDocument::sigRecoveredChanged, this, updateTitle)
            << connect(doc, &KisDocument::sigSavingFinished, this, updateTitle)
            << connect(doc, &KisDocument::sigCompleteBackgroundSaving, this, updateTitle);
    }
    updateDocumentTitle();
    // Scope the alternate binding to this canvas so editors still receive S.
    if (auto canvas = viewManager()->canvas()) {
        const auto name = QStringLiteral("skrita_previous_brush");
        auto shortcut = canvas->findChild<QShortcut *>(name);
        if (!shortcut) {
            shortcut = new QShortcut(QKeySequence(Qt::Key_S), canvas);
            shortcut->setObjectName(name);
            shortcut->setContext(Qt::WidgetShortcut);
            shortcut->setAutoRepeat(false);
            connect(shortcut, &QShortcut::activated, this, [this] {
                if (m_active) {
                    if (auto previous = nativeAction("previous_preset")) previous->trigger();
                }
            });
        }
        bool available = true;
        for (auto action : viewManager()->actionCollection()->actions()) {
            if (action->shortcuts().contains(shortcut->key())) {
                available = false;
                break;
            }
        }
        shortcut->setEnabled(available);
    }
    Q_EMIT documentContextChanged();
    QTimer::singleShot(0, this, &SkritaWorkspace::restoreEditors);
}

void SkritaWorkspace::updateDocumentTitle()
{
    const auto doc = activeDocument();
    const QString text = SkritaDocumentTools::documentTitle(doc);
    if (m_title) {
        m_title->setText(text);
        m_title->setToolTip(SkritaDocumentTools::documentToolTip(doc));
        m_title->setAccessibleName(text);
    }
    if (m_window) {
        const QString windowTitle = doc ? i18n("%1 — Skrita", text) : i18n("Skrita");
        if (m_window->windowTitle() != windowTitle) m_window->setWindowTitle(windowTitle);
    }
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
    m_normalState = m_window->saveState();
    m_normalMenu = !m_window->menuBar()->isHidden();
    m_normalStatus = !m_window->statusBar()->isHidden();
    cfg->setValue("state", m_normalState);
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
    QByteArray state = cfg->value("state").toByteArray();
    if (state.isEmpty()) {
        state = QByteArray::fromBase64(m_nativeConfigGroup.readEntry("State", QByteArray()));
    }
    bool ok = !state.isEmpty() && m_window->restoreWorkspaceState(state);
    if (!ok) {
        auto fallback = KisResourceServerProvider::instance()->workspaceServer()->resource("", "", "Default");
        // Layout data only: do not broadcast native workspace paint preferences.
        if (fallback) ok = m_window->restoreWorkspaceState(fallback->dockerState());
    }
    m_window->menuBar()->setVisible(cfg->value("menu", true).toBool());
    m_window->statusBar()->setVisible(cfg->value("status", true).toBool());
    return ok;
}

void SkritaWorkspace::preserveNativeSettings()
{
    if (m_normalState.isEmpty() || !m_nativeConfigGroup.isValid()) return;
    // Native welcome/close handlers can explicitly save even with autosave off.
    // Preserve their geometry, but never publish Skrita chrome as native state.
    m_nativeConfigGroup.writeEntry("State", m_normalState.toBase64());
    m_nativeConfigGroup.writeEntry("MenuBar", m_normalMenu ? "Enabled" : "Disabled");
    m_nativeConfigGroup.writeEntry("StatusBar", m_normalStatus ? "Enabled" : "Disabled");
    m_nativeConfigGroup.sync();
}

void SkritaWorkspace::enterWorkspace()
{
    if (m_active || !m_window || !m_initialized) return;
    QScopedValueRollback<bool> changing(m_changingWorkspace, true);
    // Native recovery is hidden bookkeeping only, before this shell's first
    // paint. Corrupt/unwritable settings must never prevent Skrita entry.
    const bool updates = m_window->updatesEnabled();
    m_window->setUpdatesEnabled(false);
    Q_EMIT cancelInteractions();
    exitCanvasOnly();
    m_nativeConfigGroup = m_window->windowStateConfig();
    loadNormal();
    if (!saveNormal()) qWarning() << "Skrita: cannot persist native layout snapshot; keeping Skrita active";
    m_window->resetAutoSaveSettings();
    m_active = true;
    m_reset->setEnabled(true);
    refreshWorkspace();
    showOverlays();
    m_window->setUpdatesEnabled(updates);
    Q_EMIT workspaceActiveChanged(true);
}

void SkritaWorkspace::updateEmptyShell()
{
    if (!m_emptyShell || !overlayParent()) return;
    // The active view may still point at the outgoing view during destruction.
    const auto stack = qobject_cast<QStackedWidget *>(overlayParent());
    const bool empty = !activeDocument() || (stack && stack->currentIndex() == 0);
    m_emptyShell->setGeometry(overlayParent()->rect());
    m_emptyShell->setVisible(m_active && empty);
    const bool enteringDocument = !empty && !m_showingDocument;
    for (auto it = m_overlays.begin(); it != m_overlays.end(); ++it) {
        if (!it->widget) continue;
        if (empty) {
            if (m_showingDocument) it->visible = !it->widget->isHidden();
            it->widget->hide();
        }
    }
    m_showingDocument = !empty;
    syncOverlayToggles();
    // Resolve responsive defaults at document entry, not at the undersized
    // welcome/startup geometry. Explicit saved preferences still win.
    if (enteringDocument) {
        showOverlays();
        QTimer::singleShot(0, this, &SkritaWorkspace::restoreEditors);
    }
    if (m_active && empty) m_emptyShell->raise();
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
    for (auto bar : m_window->findChildren<QToolBar *>()) if (bar != m_toolbar && bar != m_menuStrip) bar->hide();
    m_window->menuBar()->hide();
    m_window->statusBar()->hide();
    m_menuStrip->show();
    m_toolbar->show();
    m_toolbarPanel->setVisible(m_toolbarToggle->isChecked());
    // Resolve native dock removal before component defaults/clamping use the
    // central rectangle, including windows created from another window.
    m_window->layout()->activate();
    updateEmptyShell();
    preserveNativeSettings();
    // Do not reload saved placement or recapture normal state on view changes.
    // QStackedWidget raises its current page; child overlays must be above it.
    raiseOverlays();
    clampOverlays();
}

void SkritaWorkspace::raiseOverlays()
{
    if (m_toolbarPanel && !m_toolbarPanel->isHidden()) m_toolbarPanel->raise();
    // Registration order is stable: palettes behind the pucks and lagoon.
    // QHash iteration order must never decide which overlay gets pointer hits.
    for (const auto &id : m_overlayOrder) {
        const auto widget = m_overlays.value(id).widget;
        if (widget && !widget->isHidden()) widget->raise();
    }
}

bool SkritaWorkspace::registerOverlay(const QString &id, QWidget *widget, const QRect &defaults, QAction *toggle)
{
    if (!m_initialized || id.isEmpty() || !widget || m_overlays.contains(id) || !defaults.isValid()) return false;
    widget->setParent(overlayParent(), Qt::Widget);
    widget->setObjectName(QStringLiteral("skrita_overlay_") + id);
    m_overlays.insert(id, Overlay{widget, defaults, true, toggle});
    m_overlayOrder.append(id);
    if (toggle) {
        m_toolbar->insertAction(m_toolbar->findChild<QAction *>(QStringLiteral("skrita_component_anchor")), toggle);
        auto button = qobject_cast<QToolButton *>(m_toolbar->widgetForAction(toggle));
        if (button) {
            button->setMinimumSize(44, 44);
            button->setFocusPolicy(Qt::TabFocus);
            const bool brushes = id == QStringLiteral("favourites");
            const bool layers = id == QStringLiteral("layers");
            toggle->setCheckable(true);
            toggle->setText(brushes ? i18n("Brushes") : layers ? i18n("Layers") : i18n("Size + Colour"));
            toggle->setToolTip(brushes ? i18n("Show or hide the brush palette") :
                               layers ? i18n("Show or hide the layer editor") :
                               i18n("Show or hide the two circular controls for brush size, opacity and colour"));
            button->setToolButtonStyle(Qt::ToolButtonTextOnly);
            button->setAccessibleName(toggle->text());
            button->setMinimumWidth(button->fontMetrics().horizontalAdvance(toggle->text()) + 18);
        }
        connect(toggle, &QAction::triggered, this, [this, id](bool) {
            auto &overlay = m_overlays[id];
            if (!m_active || !activeDocument() || !overlay.widget) return;
            if (id == QStringLiteral("brush_puck")) {
                const auto other = m_overlays.value(QStringLiteral("colour_puck")).widget;
                const bool show = overlay.widget->isHidden() || (other && other->isHidden());
                if (other) {
                    other->setVisible(show);
                    saveOverlay(QStringLiteral("colour_puck"));
                }
                overlay.visible = show;
            } else {
                overlay.visible = overlay.widget->isHidden();
            }
            overlay.widget->setVisible(overlay.visible);
            overlay.widget->raise();
            clampOverlays();
            saveOverlay(id);
        });
    }
    showOverlays();
    return true;
}

void SkritaWorkspace::syncOverlayToggles()
{
    for (auto it = m_panelActions.cbegin(); it != m_panelActions.cend(); ++it) {
        if (!it.value()) continue;
        it.value()->setEnabled(m_showingDocument);
        it.value()->setChecked(m_showingDocument && !it.key()->isHidden());
    }
    const auto colour = m_overlays.value(QStringLiteral("colour_puck")).widget;
    for (auto it = m_overlays.cbegin(); it != m_overlays.cend(); ++it) {
        if (!it->toggle) continue;
        const bool complete = it.key() != QStringLiteral("brush_puck") || !colour || !colour->isHidden();
        it->toggle->setEnabled(m_showingDocument);
        it->toggle->setChecked(m_showingDocument && complete && it->widget && !it->widget->isHidden());
    }
}

void SkritaWorkspace::saveOverlay(const QString &id)
{
    auto it = m_overlays.find(id);
    if (!m_active || !m_showingDocument || it == m_overlays.end() || !it->widget) return;
    it->visible = !it->widget->isHidden();
    if (id == QStringLiteral("favourites") && it->visible) clampOverlays();
    syncOverlayToggles();
    QScopedPointer<QSettings> cfg(settings(nullptr));
    cfg->setValue("overlays/" + id + "/geometry", it->widget->geometry());
    cfg->setValue("overlays/" + id + "/visible", it->visible);
}

void SkritaWorkspace::showOverlays()
{
    if (!m_showingDocument) {
        for (const auto &overlay : m_overlays) if (overlay.widget) overlay.widget->hide();
        return;
    }
    QScopedPointer<QSettings> cfg(settings(nullptr));
    for (auto it = m_overlays.begin(); it != m_overlays.end(); ++it) {
        if (!it->widget) continue;
        const int width = overlayParent()->width();
        const bool layers = it.key() == QStringLiteral("layers");
        const bool favourites = it.key() == QStringLiteral("favourites");
        QRect initial = it->defaults;
        if (layers) {
            initial.setWidth(width < 1100 ? 240 : 260);
            initial.moveLeft(qMax(0, width - initial.width() - 16));
        }
        QRect saved = cfg->value("overlays/" + it.key() + "/geometry", initial).toRect();
        // Migrate only the former default alignment, leaving custom positions alone.
        if ((favourites || it.key().endsWith(QStringLiteral("_puck"))) && saved.top() == 64)
            saved.moveTop(98);
        it->widget->setGeometry(saved.isValid() ? saved : initial);
        const bool visible = (!layers || width >= 1100) && (!favourites || width >= 900);
        it->visible = cfg->value("overlays/" + it.key() + "/visible", visible).toBool();
        it->widget->setVisible(m_active && it->visible);
        it->widget->raise();
    }
    updateEmptyShell();
    raiseOverlays();
    clampOverlays();
}

void SkritaWorkspace::clampOverlays()
{
    if (!overlayParent()) return;
    placeToolbar();
    const QRect bounds = overlayParent()->rect();
    for (const auto &overlay : m_overlays) {
        if (!overlay.widget) continue;
        QSize size = overlay.widget->size().boundedTo(bounds.size());
        if (overlay.widget->objectName() == QStringLiteral("skrita_overlay_favourites") &&
            overlay.widget->x() < 60 && bounds.height() >= 420) {
            // Keep the collapsed lagoon clear of the palette's bottom controls.
            size.setHeight(qMin(size.height(), bounds.height() - 60));
        }
        if (overlay.widget->objectName() == QStringLiteral("skrita_overlay_layers")) {
            size.setWidth(qMin(bounds.width(), bounds.width() < 1100 ? 240 : 260));
        }
        QPoint position(qBound(0, overlay.widget->x(), qMax(0, bounds.width() - size.width())),
                        qBound(0, overlay.widget->y(), qMax(0, bounds.height() - size.height())));
        if (overlay.widget->objectName() == QStringLiteral("skrita_overlay_favourites") && position.x() < 60)
            position.setY(qBound(0, position.y(), qMax(0, bounds.height() - size.height() - 60)));
        overlay.widget->setGeometry(QRect(position, size));
    }

    // Older profiles place the pucks inside the wider palette. Also leave
    // the palette grip accessible after resizing it over either puck.
    const auto palette = m_overlays.value(QStringLiteral("favourites")).widget;
    if (!palette || palette->isHidden()) return;
    QRect occupied = palette->geometry();
    for (const auto &id : {QStringLiteral("brush_puck"), QStringLiteral("colour_puck")}) {
        const auto puck = m_overlays.value(id).widget;
        if (!puck || puck->isHidden()) continue;
        if (occupied.intersects(puck->geometry())) {
            const int right = occupied.right() + 13;
            const int left = occupied.left() - 12 - puck->width();
            if (right + puck->width() <= bounds.width()) puck->move(right, puck->y());
            else if (left >= 0) puck->move(left, puck->y());
            occupied = occupied.united(puck->geometry());
        }
    }
}

void SkritaWorkspace::resetLayout()
{
    if (!m_active) return;
    Q_EMIT cancelInteractions();
    QScopedPointer<QSettings> cfg(settings(nullptr));
    cfg->remove("overlays");
    for (const auto &action : m_editorActions) {
        if (action && action->isChecked()) action->trigger();
    }
    m_toolbarToggle->setChecked(true);
    m_toolbarPanel->show();
    showOverlays();
    Q_EMIT layoutReset();
}

void SkritaWorkspace::placeToolbar()
{
    if (!m_toolbarPanel || !overlayParent()) return;
    const int width = overlayParent()->width();
    m_toolbarPanel->resize(qMin(1240, qMax(1, width - 16)), 50);
    int top = 6;
    if (m_showingDocument) {
        // The MDI tab row lives inside the central widget, above the canvas.
        top += 32;
        for (auto tab : overlayParent()->findChildren<QTabBar *>()) {
            if (tab->isVisible() && qobject_cast<QMdiArea *>(tab->parentWidget())) {
                top = tab->mapTo(overlayParent(), tab->rect().bottomLeft()).y() + 7;
                break;
            }
        }
    }
    m_toolbarGrip->place(QPoint((width - m_toolbarPanel->width()) / 2, top));
}

void SkritaWorkspace::fitToolbar()
{
    if (!m_toolbar) return;
    const bool compact = m_toolbar->width() < 1170;
    if (auto fill = m_toolbar->findChild<QToolButton *>(QStringLiteral("skrita_fill"))) {
        fill->setMinimumWidth(compact ? 60 : 94);
        fill->setToolButtonStyle(compact ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    }
    if (auto title = m_toolbar->findChild<QAction *>(QStringLiteral("skrita_document_title")))
        title->setVisible(m_toolbar->width() >= 1300);
    if (auto indicator = m_toolbar->findChild<QToolButton *>(QStringLiteral("skrita_current_brush_indicator"))) {
        indicator->setToolButtonStyle(compact ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
        indicator->setMinimumWidth(compact ? 44 : 148);
        indicator->setMaximumWidth(compact ? 44 : 240);
    }
    if (auto action = nativeAction("KritaShape/KisToolBrush")) {
        if (auto draw = qobject_cast<QToolButton *>(m_toolbar->widgetForAction(action)))
            draw->setToolButtonStyle(compact ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    }
    if (auto action = m_overlays.value(QStringLiteral("brush_puck")).toggle) {
        action->setText(compact ? i18n("Pucks") : i18n("Size + Colour"));
        if (auto button = m_toolbar->widgetForAction(action))
            button->setMinimumWidth(button->fontMetrics().horizontalAdvance(action->text()) + 32);
    }
    auto group = m_toolbar->findChild<QWidget *>(QStringLiteral("skrita_canvas_tools"));
    if (auto controls = dynamic_cast<SkritaCanvasToolsDetail::Controls *>(group)) controls->setCompact(compact);
}

bool SkritaWorkspace::eventFilter(QObject *watched, QEvent *event)
{
    if (m_active && (event->type() == QEvent::Show || event->type() == QEvent::Hide)) {
        auto action = m_panelActions.value(qobject_cast<QWidget *>(watched));
        if (action) {
            const bool shown = event->type() == QEvent::Show;
            action->setChecked(m_showingDocument && shown);
            if (m_editorActions.contains(action) && m_showingDocument && !m_changingDocument &&
                !m_changingWorkspace && m_window && m_window->isVisible() && activeDocument()) {
                QScopedPointer<QSettings> cfg(settings(nullptr));
                cfg->setValue("overlays/editors/" + action->objectName(), shown);
            }
        }
    }
    // Native TabBarFilter calls KisView::getTitle(), bypassing windowTitle.
    // Handle its tooltip before that object filter can restore “Not Saved”.
    if (m_initialized && event->type() == QEvent::ToolTip) {
        auto tab = qobject_cast<QTabBar *>(watched);
        if (tab && m_window && m_window->isAncestorOf(tab) &&
            tab->parentWidget() && tab->parentWidget()->inherits("QMdiArea")) {
            const auto help = static_cast<QHelpEvent *>(event);
            const int index = tab->tabAt(help->pos());
            if (index >= 0) {
                // Use the displayed tab title, including after tabs are moved.
                // Creation/activation-order subwindow lists need not match it.
                QToolTip::showText(help->globalPos(), tab->tabText(index) + QLatin1Char('\n') +
                    i18n("Recovery copies do not replace Save."), tab);
                return true;
            }
        }
    }
    if (watched == m_toolbar && event->type() == QEvent::Resize) fitToolbar();
    if (watched == m_window && event->type() == QEvent::Show) {
        initialize();
        refreshWorkspace();
    }
    if (m_active && (event->type() == QEvent::ApplicationDeactivate ||
                    (watched == m_window && event->type() == QEvent::WindowDeactivate))) Q_EMIT cancelInteractions();
    if (m_active && !m_changingWorkspace &&
        (event->type() == QEvent::Show || event->type() == QEvent::ZOrderChange)) {
        auto widget = qobject_cast<QWidget *>(watched);
        if (widget && (widget->window() == m_window || widget->parentWidget() == m_window) &&
            ((event->type() == QEvent::Show &&
              (qobject_cast<QDockWidget *>(widget) || qobject_cast<QToolBar *>(widget) ||
               qobject_cast<QMenuBar *>(widget) || qobject_cast<QStatusBar *>(widget))) ||
             (event->type() == QEvent::ZOrderChange && widget != m_emptyShell && widget->parentWidget() == overlayParent() &&
              !widget->objectName().startsWith(QStringLiteral("skrita_overlay_"))))) {
            // Hide native chrome in its Show delivery, before it can paint.
            if (event->type() == QEvent::Show && widget != m_toolbar && widget != m_menuStrip) {
                QScopedValueRollback<bool> changing(m_changingWorkspace, true);
                widget->hide();
            }
            raiseOverlays();
            if (m_emptyShell && !m_emptyShell->isHidden()) m_emptyShell->raise();
            queueWorkspaceRefresh();
        }
    }
    if (m_active && (watched == m_toolbar || watched == m_menuStrip) && event->type() == QEvent::Hide) queueWorkspaceRefresh();
    if (m_active && watched == overlayParent() && event->type() == QEvent::Resize) {
        QScopedValueRollback<bool> changing(m_changingDocument, true);
        Q_EMIT cancelInteractions();
        QTimer::singleShot(0, this, &SkritaWorkspace::restoreEditors);
        if (m_emptyShell) m_emptyShell->setGeometry(overlayParent()->rect());
        // A native restore can briefly shrink the central widget before its
        // dockers are suppressed. Clamp only after that handler completes.
        queueWorkspaceRefresh();
    }
    if (m_active && watched == m_window && event->type() == QEvent::ScreenChangeInternal) {
        Q_EMIT cancelInteractions();
        QTimer::singleShot(0, this, &SkritaWorkspace::clampOverlays);
    }
    if (m_active && event->type() == QEvent::Close) {
        auto widget = qobject_cast<QWidget *>(watched);
        if (widget && (widget == m_window ||
            (m_window && m_window->isAncestorOf(widget) &&
             (qobject_cast<QMdiSubWindow *>(widget) || qobject_cast<KisView *>(widget))))) {
            QScopedValueRollback<bool> changing(m_changingDocument, true);
            Q_EMIT cancelInteractions();
            for (const auto &id : m_overlayOrder) saveOverlay(id);
            // Close may be cancelled or enter a nested native save dialog.
            // Never leave Skrita; reconcile only after the close handler.
            queueWorkspaceRefresh();
        }
    }
    return KisActionPlugin::eventFilter(watched, event);
}

#include "SkritaWorkspace.moc"
