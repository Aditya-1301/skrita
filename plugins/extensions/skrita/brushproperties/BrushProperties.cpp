// SPDX-License-Identifier: GPL-2.0-or-later
#include "BrushProperties.h"
#include "../SkritaWorkspace.h"
#include "../brushes/PaletteStyle.h"

#include <KisViewManager.h>
#include <KisDocument.h>
#include <KisGlobalResourcesInterface.h>
#include <kis_canvas_resource_provider.h>
#include <kis_image_config.h>
#include <kis_node.h>
#include <kis_paintop_options_model.h>
#include <kis_paintop_option.h>
#include <kis_categorized_list_view.h>
#include <kis_categorized_item_delegate.h>
#include <brushengine/kis_locked_properties_server.h>
#include <brushengine/kis_paintop_config_widget.h>
#include <brushengine/kis_paintop_registry.h>
#include <brushengine/kis_paintop_preset.h>
#include <brushengine/kis_paintop_settings.h>
#include <brushengine/KisPaintOpPresetUpdateProxy.h>
#include <widgets/KisLodAvailabilityData.h>
#include <widgets/kis_scratch_pad.h>
#include <KoCanvasResourceProvider.h>
#include <KoCanvasResourcesIds.h>
#include <kactioncollection.h>

#include <QAction>
#include <QApplication>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSlider>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>

namespace {
// Only these two engines expose the real Flow option in this source tree.
// uniformProperties() is not a capability test: its base implementation adds
// flow for every engine, including engines which never consume FlowValue.
bool supportsFlow(const QString &engine)
{
    return engine == QStringLiteral("paintbrush") || engine == QStringLiteral("tangentnormal");
}

// The native delegate uses QApplication's palette for category headers.
// Keep native row rendering and interactions, but use the panel's local colors.
class LocalOptionDelegate final : public KisCategorizedItemDelegate
{
public:
    explicit LocalOptionDelegate(QObject *parent) : KisCategorizedItemDelegate(parent) {}
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        if (!index.data(__CategorizedListModelBase::IsHeaderRole).toBool()) {
            KisCategorizedItemDelegate::paint(painter, option, index);
            return;
        }
        painter->save();
        painter->fillRect(option.rect, QColor("#dce1e3"));
        painter->setPen(QColor("#45484a"));
        painter->drawText(option.rect.adjusted(18, 0, -3, 0), Qt::AlignCenter, index.data().toString());
        QStyleOption arrow;
        arrow.rect = QRect(option.rect.left()+4, option.rect.center().y()-5, 10, 10);
        arrow.palette = option.palette;
        const bool expanded = index.data(__CategorizedListModelBase::ExpandCategoryRole).toBool();
        QApplication::style()->drawPrimitive(expanded ? QStyle::PE_IndicatorArrowDown : QStyle::PE_IndicatorArrowRight,
                                             &arrow, painter);
        painter->restore();
    }
};

struct Control {
    QWidget *row = nullptr;
    QSlider *slider = nullptr;
    QDoubleSpinBox *number = nullptr;
};

class BrushProperties final : public QFrame
{
public:
    BrushProperties(SkritaWorkspace *workspace, KisViewManager *view)
        : QFrame(workspace->overlayParent()), m_workspace(workspace), m_view(view)
    {
        setObjectName(QStringLiteral("skrita_overlay_brush_properties"));
        setAccessibleName(tr("Brush Properties"));
        setFrameShape(QFrame::StyledPanel);
        setAutoFillBackground(true);
        setFocusPolicy(Qt::StrongFocus);
        SkritaVisual::apply(this);
        setStyleSheet(styleSheet() + QStringLiteral(
            "QTabWidget::pane { background:#ededec;border:1px solid #b8bbbb; }"
            "QTabBar::tab { background:#e0e2e2;color:#45484a;border:1px solid #b8bbbb;padding:7px 12px; }"
            "QTabBar::tab:selected { background:#f7f7f6;border-bottom-color:#f7f7f6; }"
            "QWidget#skrita_brush_properties_basic,QWidget#skrita_brush_properties_advanced { background:#ededec; }"
            "QWidget#skrita_brush_properties_engine { background:#ededec; }"
            "QListView { color:#45484a;background:#f7f7f6;selection-background-color:#d3e3ed;selection-color:#303a40; }"
            "QSlider::groove:horizontal { background:#c9cecf;height:4px;border-radius:0px; }"
            "QSlider::handle:horizontal { background:#7f9db0;border:1px solid #597a90;width:15px;margin:-7px 0;border-radius:0px; }"));
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(10, 8, 10, 10);
        layout->setSpacing(8);
        auto *heading = new QHBoxLayout;
        m_grip = new QLabel(tr("⠿  Brush Properties"), this);
        m_grip->setMinimumHeight(36);
        m_grip->setCursor(Qt::SizeAllCursor);
        m_grip->setAccessibleName(tr("Move Brush Properties"));
        m_grip->installEventFilter(this);
        QFont titleFont = font(); titleFont.setBold(true); m_grip->setFont(titleFont);
        auto *close = new QToolButton(this);
        close->setObjectName(QStringLiteral("skrita_brush_properties_close"));
        close->setIcon(SkritaVisual::icon(SkritaVisual::Close));
        close->setAccessibleName(tr("Close Brush Properties"));
        close->setToolTip(tr("Close; keep applied brush changes"));
        close->setFixedSize(36, 36);
        connect(close, &QToolButton::clicked, this, [this] { closePanel(); });
        heading->addWidget(m_grip, 1); heading->addWidget(close);
        layout->addLayout(heading);
        m_presetLabel = new QLabel(this);
        m_presetLabel->setWordWrap(true);
        m_presetLabel->setObjectName(QStringLiteral("skrita_brush_properties_preset"));
        layout->addWidget(m_presetLabel);
        m_tabs = new QTabWidget(this);
        m_tabs->setObjectName(QStringLiteral("skrita_brush_properties_tabs"));
        layout->addWidget(m_tabs, 1);
        auto *basic = new QWidget(m_tabs);
        basic->setObjectName(QStringLiteral("skrita_brush_properties_basic"));
        basic->setAutoFillBackground(true);
        auto *basicLayout = new QVBoxLayout(basic);
        basicLayout->setContentsMargins(4, 10, 4, 4);
        m_size = addControl(basicLayout, tr("Size"), QStringLiteral("size"), 0.01,
                            KisImageConfig(true).maxBrushSize(), tr(" px"), 2);
        m_opacity = addControl(basicLayout, tr("Opacity"), QStringLiteral("opacity"), 0, 100, tr(" %"), 1);
        m_flow = addControl(basicLayout, tr("Flow"), QStringLiteral("flow"), 0, 100, tr(" %"), 1);
        auto *previewHeader = new QHBoxLayout;
        previewHeader->addWidget(new QLabel(tr("Try the current brush"), basic), 1);
        auto *clear = new QPushButton(tr("Clear"), basic);
        clear->setMinimumHeight(32);
        previewHeader->addWidget(clear);
        basicLayout->addLayout(previewHeader);
        m_scratch = new KisScratchPad(basic);
        m_scratch->setObjectName(QStringLiteral("skrita_brush_properties_scratchpad"));
        m_scratch->setAccessibleName(tr("Native brush stroke preview"));
        m_scratch->setMinimumHeight(112);
        m_scratch->setMaximumHeight(180);
        m_scratch->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        m_scratch->setupScratchPad(resources(), Qt::white);
        m_scratch->setModeManually(false);
        m_scratch->setModeType(QStringLiteral("painting"));
        m_scratch->setCanvasZoomLink(false);
        m_scratch->setScale(1.0, 1.0);
        basicLayout->addWidget(m_scratch, 1);
        m_previewNote = new QLabel(basic);
        m_previewNote->setWordWrap(true);
        basicLayout->addWidget(m_previewNote);
        connect(clear, &QPushButton::clicked, m_scratch, &KisScratchPad::fillDefault);
        auto *basicScroll = new QScrollArea(m_tabs);
        basicScroll->setWidgetResizable(true);
        basicScroll->setWidget(basic);
        SkritaVisual::apply(basic);
        basic->setStyleSheet(basic->styleSheet() + QStringLiteral("QWidget { background:#ededec;color:#45484a; }"));
        m_tabs->addTab(basicScroll, tr("Basic"));
        auto *advanced = new QWidget(m_tabs);
        advanced->setObjectName(QStringLiteral("skrita_brush_properties_advanced"));
        advanced->setAutoFillBackground(true);
        auto *advancedLayout = new QVBoxLayout(advanced);
        advancedLayout->setContentsMargins(0, 6, 0, 0);
        m_engineNote = new QLabel(advanced);
        m_engineNote->setWordWrap(true);
        advancedLayout->addWidget(m_engineNote);
        m_engineScroll = new QScrollArea(advanced);
        m_engineScroll->setObjectName(QStringLiteral("skrita_brush_properties_engine_scroll"));
        m_engineScroll->setWidgetResizable(true);
        advancedLayout->addWidget(m_engineScroll, 1);
        m_tabs->addTab(advanced, tr("Advanced"));
        m_semantics = new QLabel(tr("Changes apply immediately. Close keeps session changes.\nPresets are not saved to disk here."), this);
        m_semantics->setWordWrap(true);
        layout->addWidget(m_semantics);
        connect(m_tabs, &QTabWidget::currentChanged, this, [this](int tab) {
            if (tab == 1) ensureEngine();
            fitPanel(tab == 1);
        });
        connect(m_size.number, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) { changeBasic(0, value); });
        connect(m_opacity.number, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) { changeBasic(1, value); });
        connect(m_flow.number, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) { changeBasic(2, value); });
        connect(workspace, &SkritaWorkspace::cancelInteractions, this, [this] { cancelControl(); discardTyping(); stopMove(); resetScratch(); }, Qt::DirectConnection);
        connect(workspace, &SkritaWorkspace::documentContextChanged, this, [this] { bindContext(); });
        connect(workspace, &SkritaWorkspace::workspaceActiveChanged, this, [this](bool active) { if (!active) closePanel(); });
        connect(view, &QObject::destroyed, this, [this] {
            hide();
            disconnect(m_documentConnection); disconnect(m_presetConnection);
            delete m_scratch; m_scratch = nullptr;
            delete m_engineScroll->takeWidget(); m_engine = nullptr;
            m_view = nullptr;
        });
        connect(resources(), &KisCanvasResourceProvider::sigPaintOpPresetChanged, this, [this](KisPaintOpPresetSP) { bindContext(); });
        connect(resources(), &KisCanvasResourceProvider::sigNodeChanged, this, [this](KisNodeSP) {
            if (isVisible() && m_engine && usable() && m_preset == resources()->currentPreset()) {
                cancelControl();
                discardTyping();
                resetScratch();
                syncBasic();
                queueEngineRead();
            } else if (isVisible() || m_engine) {
                bindContext();
            }
        });
        connect(resources()->resourceManager(), &KoCanvasResourceProvider::canvasResourceChanged, this,
                [this](int key, const QVariant &) {
            if (key == KoCanvasResource::Size || key == KoCanvasResource::Opacity || key == KoCanvasResource::Flow) {
                syncBasic();
            }
        });
        parentWidget()->installEventFilter(this);
        qApp->installEventFilter(this);
        hide();
        bindContext();
    }

    ~BrushProperties() override
    {
        stopMove();
        qApp->removeEventFilter(this);
        // Scratchpad uses the resource provider; release it before the view dies.
        delete m_scratch;
    }

    void openPanel()
    {
        if (!m_workspace || !m_workspace->isActive() || !m_view) return;
        m_previousFocus = QApplication::focusWidget();
        bindContext(true);
        fitPanel(m_tabs->currentIndex() == 1);
        if (!m_placed) {
            move(qMax(0, (parentWidget()->width() - width()) / 2), 58);
            m_placed = true;
        }
        clampPosition();
        show(); raise(); queueRaise();
        m_size.number->setFocus(Qt::OtherFocusReason);
    }

private:
    KisCanvasResourceProvider *resources() const { return m_view ? m_view->canvasResourceProvider() : nullptr; }
    bool usable() const
    {
        return m_workspace && m_workspace->isActive() && m_view && m_document &&
               m_document == m_workspace->activeDocument() && m_view->image() && resources() &&
               resources()->currentPreset() && resources()->currentPreset()->valid();
    }
    Control addControl(QVBoxLayout *layout, const QString &label, const QString &name,
                       double minimum, double maximum, const QString &suffix, int decimals)
    {
        Control control;
        control.row = new QWidget(this);
        auto *box = new QVBoxLayout(control.row); box->setContentsMargins(0, 0, 0, 0); box->setSpacing(2);
        auto *top = new QHBoxLayout;
        auto *caption = new QLabel(label, control.row);
        control.number = new QDoubleSpinBox(control.row);
        control.number->setObjectName(QStringLiteral("skrita_brush_properties_") + name);
        control.number->setAccessibleName(label);
        control.number->setRange(minimum, maximum);
        control.number->setDecimals(decimals);
        control.number->setSuffix(suffix);
        control.number->setKeyboardTracking(false);
        control.number->setMinimumHeight(34);
        control.number->setMinimumWidth(112);
        caption->setBuddy(control.number);
        top->addWidget(caption, 1); top->addWidget(control.number);
        box->addLayout(top);
        control.slider = new QSlider(Qt::Horizontal, control.row);
        control.slider->setObjectName(QStringLiteral("skrita_brush_properties_") + name + QStringLiteral("_slider"));
        control.slider->setAccessibleName(label);
        control.slider->setRange(0, 1000);
        control.slider->setMinimumHeight(28);
        box->addWidget(control.slider);
        layout->addWidget(control.row);
        connect(control.slider, &QSlider::valueChanged, control.row, [control, name](int value) {
            const double result = name == QStringLiteral("size")
                ? std::exp(std::log(control.number->minimum()) + value / 1000.0 *
                           std::log(control.number->maximum() / control.number->minimum()))
                : value / 10.0;
            control.number->setValue(result);
        });
        return control;
    }
    void updateControl(const Control &control, double value, bool logarithmic = false)
    {
        QSignalBlocker numberBlock(control.number), sliderBlock(control.slider);
        if (logarithmic && value > control.number->maximum()) control.number->setMaximum(value);
        control.number->setValue(value);
        const double fraction = logarithmic
            ? std::log(qMax(control.number->minimum(), value) / control.number->minimum()) /
              std::log(control.number->maximum() / control.number->minimum())
            : value / 100.0;
        control.slider->setValue(qRound(qBound(0.0, fraction, 1.0) * 1000));
    }
    void syncBasic()
    {
        const bool enabled = usable();
        m_size.row->setEnabled(enabled); m_opacity.row->setEnabled(enabled);
        if (!resources() || !resources()->currentPreset()) return;
        updateControl(m_size, resources()->size(), true);
        updateControl(m_opacity, resources()->opacity() * 100.0);
        const bool flow = supportsFlow(resources()->currentPreset()->paintOp().id());
        m_flow.row->setVisible(flow);
        m_flow.row->setEnabled(enabled && flow);
        updateControl(m_flow, resources()->flow() * 100.0);
    }
    void changeBasic(int kind, double value)
    {
        if (m_cancellingControl || !usable()) { syncBasic(); return; }
        m_writing = true;
        if (kind == 0) resources()->setSize(value);
        else if (kind == 1) resources()->setOpacity(value / 100.0);
        else if (supportsFlow(resources()->currentPreset()->paintOp().id())) resources()->setFlow(value / 100.0);
        m_writing = false;
        syncBasic();
        queueEngineRead();
    }
    void resetScratch()
    {
        if (!m_scratch) return;
        m_scratch->resetState();
    }
    void bindContext(bool opening = false)
    {
        if (m_binding) return;
        m_binding = true;
        cancelControl(); discardTyping(); stopMove(); resetScratch();
        disconnect(m_presetConnection); disconnect(m_documentConnection);
        m_document = m_workspace ? m_workspace->activeDocument() : nullptr;
        if (m_document) m_documentConnection = connect(m_document, &QObject::destroyed, this, [this] {
            m_document = nullptr; resetScratch(); bindContext();
        });
        m_preset = resources() ? resources()->currentPreset() : KisPaintOpPresetSP();
        if (m_preset) {
            m_presetConnection = connect(m_preset->updateProxy(), &KisPaintOpPresetUpdateProxy::sigSettingsChangedUncompressed,
                                         this, [this] { syncBasic(); if (!m_writing) queueEngineRead(); });
        }
        m_presetLabel->setText(m_preset ? tr("%1 · %2").arg(m_preset->name(), m_preset->paintOp().name().isEmpty() ? m_preset->paintOp().id() : m_preset->paintOp().name()) : tr("Open a document and select a brush."));
        delete m_engineScroll->takeWidget();
        m_engine = nullptr;
        m_engineId.clear();
        syncBasic();
        m_previewNote->setText(tr("Draw here with the current foreground color.\nPreview marks do not change the document."));
        if (m_scratch) m_scratch->setEnabled(usable());
        // A node activation can emit several resource changes. Constructing
        // the native settings UI for a hidden panel stalls every layer edit.
        // openPanel binds before show() so its scratchpad is ready immediately.
        if ((opening || isVisible()) && usable()) ensureEngine();
        else m_engineNote->setText(tr("The selected brush engine supplies its own settings."));
        m_binding = false;
    }
    void ensureEngine()
    {
        if (!usable()) {
            m_engineNote->setText(tr("Open a document and select a brush to edit its settings."));
            return;
        }
        const QString id = m_preset->paintOp().id();
        if (!m_engine || m_engineId != id) {
            delete m_engineScroll->takeWidget();
            m_engine = nullptr;
            auto *factory = KisPaintOpRegistry::instance()->get(id);
            if (factory) m_engine = factory->createConfigWidget(m_engineScroll,
                KisGlobalResourcesInterface::instance(), resources()->resourceManager()->canvasResourcesInterface());
            if (!m_engine) {
                m_engineNote->setText(tr("This brush engine does not provide an editable settings widget."));
                m_scratch->setEnabled(false);
                return;
            }
            m_engine->setObjectName(QStringLiteral("skrita_brush_properties_engine"));
            m_engineId = id;
            m_engineScroll->setWidget(m_engine);
            connect(m_engine, &KisConfigWidget::sigConfigurationItemChanged, this, [this] {
                if (!m_reading && !m_binding) writeEngine();
            });
            // Lock management is a preset-editor operation, not a brush parameter.
            // Keep all existing locks and disconnect the native lock/unlock commands.
            for (auto *list : m_engine->findChildren<KisCategorizedListView *>()) {
                list->setItemDelegate(new LocalOptionDelegate(list));
                disconnect(list, SIGNAL(lockAreaTriggered(QModelIndex)), m_engine, SLOT(lockProperties(QModelIndex)));
                disconnect(list, SIGNAL(rightClickedMenuDropSettingsTriggered()), m_engine, SLOT(slotLockPropertiesDrop()));
                disconnect(list, SIGNAL(rightClickedMenuSaveSettingsTriggered()), m_engine, SLOT(slotLockPropertiesSave()));
            }
        }
        readEngine();
    }
    void readEngine()
    {
        if (!m_engine || !usable() || m_preset != resources()->currentPreset() || m_engineId != m_preset->paintOp().id()) return;
        m_reading = true;
        m_engine->setImage(m_view->image());
        m_engine->setNode(m_view->activeNode());
        m_engine->setConfigurationSafe(m_preset->settings());
        // Native locked option pages are read-only here; unrelated options stay usable.
        bool locks = false;
        for (auto *list : m_engine->findChildren<KisCategorizedListView *>()) {
            auto *model = dynamic_cast<KisPaintOpOptionListModel *>(list->model());
            if (!model) continue;
            for (int row = 0; row < model->rowCount(QModelIndex()); ++row) {
                KisOptionInfo info;
                const auto index = model->index(row, 0);
                model->categoriesMapper()->itemFromRow(row)->setLockable(false);
                if (model->entryAt(info, index) && info.option && info.option->configurationPage()) {
                    // Same per-option property enumeration as native lockProperties().
                    // A fresh option widget's isLocked() flag does not discover locks
                    // made by another editor, so query the exported server API.
                    KisPropertiesConfigurationSP properties = new KisPropertiesConfiguration();
                    info.option->startWriteOptionSetting(properties);
                    bool locked = false;
                    for (const auto &key : properties->getPropertiesKeys()) {
                        locked |= KisLockedPropertiesServer::instance()->hasProperty(key);
                    }
                    locks |= locked;
                    auto *item = model->categoriesMapper()->itemFromRow(row);
                    item->setCheckable(info.option->isCheckable() && !locked);
                    item->setLocked(locked);
                    info.option->configurationPage()->setEnabled(!locked && info.option->isEnabled() &&
                        (!info.option->isCheckable() || info.option->isChecked()));
                }
                model->signalDataChanged(index);
            }
        }
        m_semantics->setText(locks
            ? tr("Changes apply immediately; locked Basic values follow Krita’s shared locks. Close keeps changes. No preset disk save here.")
            : tr("Changes apply immediately. Close keeps session changes.\nPresets are not saved to disk here."));
        m_engineNote->setText(locks
            ? tr("Native engine settings. Locked option pages are read-only; existing locks are preserved.")
            : tr("Native engine settings: available tip, spacing and pressure controls depend on this brush. Changes apply immediately."));
        const bool preview = m_engine->supportScratchBox();
        m_scratch->setEnabled(usable() && preview);
        m_previewNote->setText(preview
            ? tr("Draw here with the current foreground color.\nPreview marks do not change the document.")
            : tr("This engine needs a full canvas; scratchpad preview is unavailable."));
        m_reading = false;
    }
    void writeEngine()
    {
        if (m_reading || m_writing || !m_engine || !usable() || m_preset != resources()->currentPreset()) return;
        m_writing = true;
        {
            // Same atomic write used by KisPaintopBox. Keep the settings object
            // and its update listener so native resource converters stay bound.
            KisPaintOpPreset::UpdatedPostponer postponer(m_preset);
            KisLodAvailabilityData lod;
            lod.read(m_preset->settings().data());
            m_preset->settings()->resetSettings();
            m_engine->writeConfigurationSafe(m_preset->settings());
            lod.write(m_preset->settings().data());
        }
        m_writing = false;
        syncBasic();
    }
    void queueEngineRead()
    {
        if (m_readQueued) return;
        m_readQueued = true;
        QTimer::singleShot(0, this, [this] {
            m_readQueued = false;
            if (isVisible() && m_engine && !m_writing) readEngine();
        });
    }
    void cancelControl()
    {
        if (!m_controlInteraction) return;
        QPointer<QWidget> control = m_controlInteraction;
        m_controlInteraction = nullptr;
        m_cancellingControl = true;
        // Stop native slider/spinbox repeat state before rebinding resources.
        // Keep previously applied live values and consume the abandoned tail.
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(-1, -1),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(control, &release);
        if (QWidget::mouseGrabber() == control) control->releaseMouse();
        m_cancellingControl = false;
        m_ignoreControlTail = true;
    }
    void discardTyping()
    {
        // keyboardTracking(false): Escape/close/context switch drops the incomplete
        // Basic text rather than interpreting it against a different preset.
        if (resources()) syncBasic();
    }
    void closePanel()
    {
        cancelControl(); discardTyping(); stopMove(); resetScratch(); hide();
        if (m_previousFocus && m_previousFocus->isVisible()) m_previousFocus->setFocus(Qt::OtherFocusReason);
        m_previousFocus = nullptr;
    }
    void fitPanel(bool advanced)
    {
        if (!parentWidget()) return;
        resize(qMin(advanced ? 820 : 360, parentWidget()->width()),
               qMin(620, parentWidget()->height()));
        clampPosition();
    }
    void queueRaise()
    {
        if (m_raiseQueued) return;
        m_raiseQueued = true;
        QTimer::singleShot(0, this, [this] {
            m_raiseQueued = false;
            if (isVisible() && m_workspace && m_workspace->isActive()) raise();
        });
    }
    void clampPosition()
    {
        if (!parentWidget()) return;
        move(qBound(0, x(), qMax(0, parentWidget()->width() - width())),
             qBound(0, y(), qMax(0, parentWidget()->height() - height())));
    }
    void stopMove()
    {
        m_moving = false;
        if (QWidget::mouseGrabber() == m_grip) m_grip->releaseMouse();
    }
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (object == parentWidget() && event->type() == QEvent::Resize) fitPanel(m_tabs->currentIndex() == 1);
        auto *target = qobject_cast<QWidget *>(object);
        if (!m_cancellingControl && event->type() == QEvent::MouseButtonPress &&
            static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
            m_ignoreControlTail = false;
            if (target == m_size.slider || target == m_opacity.slider || target == m_flow.slider ||
                target == m_size.number || target == m_opacity.number || target == m_flow.number)
                m_controlInteraction = target;
        }
        if (!m_cancellingControl && m_ignoreControlTail &&
            (event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonRelease)) {
            if (event->type() == QEvent::MouseButtonRelease) m_ignoreControlTail = false;
            event->accept(); return true;
        }
        if (event->type() == QEvent::MouseButtonRelease) m_controlInteraction = nullptr;
        const bool inside = target && (target == this || isAncestorOf(target));
        // A workspace refresh raises its registered overlays. Re-raise this
        // transient panel once after that batch, never in response to another
        // transient panel (which could cause a perpetual raising cycle).
        if (isVisible() && target && target->parentWidget() == parentWidget() &&
            event->type() == QEvent::ZOrderChange &&
            QStringList{QStringLiteral("skrita_overlay_favourites"), QStringLiteral("skrita_overlay_layers"),
                        QStringLiteral("skrita_overlay_brush_puck"), QStringLiteral("skrita_overlay_colour_puck"),
                        QStringLiteral("skrita_overlay_lagoon")}.contains(target->objectName())) queueRaise();
        if (isVisible() && inside && event->type() == QEvent::ShortcutOverride) { event->accept(); return true; }
        if (isVisible() && inside && event->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            closePanel(); return true;
        }
        if (event->type() == QEvent::ApplicationDeactivate) { cancelControl(); discardTyping(); stopMove(); resetScratch(); }
        if (object == m_grip) {
            if (event->type() == QEvent::MouseButtonPress) {
                auto *mouse = static_cast<QMouseEvent *>(event);
                if (mouse->button() == Qt::LeftButton) {
                    m_dragOrigin = mouse->globalPos(); m_dragPosition = pos(); m_moving = true;
                    m_grip->grabMouse(); return true;
                }
            } else if (event->type() == QEvent::MouseMove && m_moving) {
                move(m_dragPosition + static_cast<QMouseEvent *>(event)->globalPos() - m_dragOrigin);
                clampPosition(); return true;
            } else if (event->type() == QEvent::MouseButtonRelease && m_moving) { stopMove(); return true; }
            else if (event->type() == QEvent::UngrabMouse) m_moving = false;
        }
        return QFrame::eventFilter(object, event);
    }
    void hideEvent(QHideEvent *event) override
    {
        cancelControl(); discardTyping(); stopMove(); resetScratch();
        QFrame::hideEvent(event);
    }

    QPointer<SkritaWorkspace> m_workspace;
    QPointer<KisViewManager> m_view;
    QPointer<KisDocument> m_document;
    QPointer<QWidget> m_previousFocus, m_controlInteraction;
    KisPaintOpPresetSP m_preset;
    QMetaObject::Connection m_presetConnection, m_documentConnection;
    QLabel *m_grip = nullptr, *m_presetLabel = nullptr, *m_engineNote = nullptr, *m_previewNote = nullptr, *m_semantics = nullptr;
    QTabWidget *m_tabs = nullptr;
    QScrollArea *m_engineScroll = nullptr;
    QPointer<KisPaintOpConfigWidget> m_engine;
    KisScratchPad *m_scratch = nullptr;
    Control m_size, m_opacity, m_flow;
    QString m_engineId;
    bool m_reading = false, m_writing = false, m_binding = false, m_readQueued = false, m_raiseQueued = false, m_placed = false, m_moving = false, m_cancellingControl = false, m_ignoreControlTail = false;
    QPoint m_dragOrigin, m_dragPosition;
};
}

QWidget *registerSkritaBrushProperties(SkritaWorkspace *workspace, KisViewManager *view)
{
    if (!workspace || !view || !workspace->overlayParent() || !view->canvasResourceProvider() ||
        !view->canvasResourceProvider()->resourceManager() || !view->actionCollection()) return nullptr;
    const QString name = QStringLiteral("skrita_open_brush_properties");
    if (auto *existing = view->actionCollection()->action(name)) {
        Q_UNUSED(existing);
        return workspace->overlayParent()->findChild<QWidget *>(QStringLiteral("skrita_overlay_brush_properties"));
    }
    auto *panel = new BrushProperties(workspace, view);
    auto *open = new QAction(QObject::tr("Brush Properties…"), panel);
    open->setObjectName(name);
    open->setIcon(SkritaVisual::icon(SkritaVisual::Controls));
    view->actionCollection()->addAction(name, open);
    QObject::connect(open, &QAction::triggered, panel, [panel] { panel->openPanel(); });
    return panel;
}
