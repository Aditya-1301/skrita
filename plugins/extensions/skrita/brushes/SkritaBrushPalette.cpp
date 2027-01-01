// SPDX-License-Identifier: GPL-2.0-or-later
#include "../FloatingPanel.h"
#include "SkritaBrushPalette.h"
#include "PaletteStyle.h"
#include "../SkritaWorkspace.h"
#include <KisViewManager.h>
#include <KoToolManager.h>
#include <KisResourceModel.h>
#include <KisTagModel.h>
#include <KisTagFilterResourceProxyModel.h>
#include <KisResourceItemChooser.h>
#include <KisResourceItemListView.h>
#include <kactioncollection.h>
#include <kis_canvas_resource_provider.h>
#include <kis_paintop_box.h>
#include <kis_paintop_preset.h>
#include <kis_preset_chooser.h>
#include <kis_node.h>
#include <QAction>
#include <QApplication>
#include <QEvent>
#include <QComboBox>
#include <QLineEdit>
#include <QFile>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QKeyEvent>
#include <QHideEvent>
#include <QShowEvent>
#include <QScrollBar>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSet>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QPointingDevice>
#endif
#include <QMouseEvent>
#include <QPointer>
#include <QPainter>
#include <QScrollArea>
#include <QSettings>
#include <QTabletEvent>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <functional>

namespace {
QPoint tabletPosition(QTabletEvent *event) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return event->globalPosition().toPoint();
#else
    return event->globalPos();
#endif
}
qint64 tabletIdentity(QTabletEvent *event) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return event->pointingDevice()->uniqueId().numericId();
#else
    return event->uniqueId();
#endif
}
// Own a complete UI sequence, including releases routed to another child.
// No pressure-dependent action; activate only on a stationary release.
class ReleaseButton : public QToolButton {
public:
    explicit ReleaseButton(QWidget *parent = nullptr) : QToolButton(parent) {
        setMinimumSize(44, 44);
        setFocusPolicy(Qt::StrongFocus);
        setAttribute(Qt::WA_AcceptTouchEvents);
        qApp->installEventFilter(this);
    }
    ~ReleaseButton() override { qApp->removeEventFilter(this); oldFocus.clear(); movePreview = {}; moveFinished = {}; finish(false); }
    std::function<void(QPoint)> movePreview;
    std::function<void(bool)> moveFinished;
    std::function<bool(QKeyEvent *)> keyAction;
    void cancel() {
        if (!owned || cancelled) return;
        cancelled = true; setDown(false);
        if (QWidget::mouseGrabber() == this) releaseMouse();
        if (moveFinished) moveFinished(false);
        // Keep only a release quarantine; never retain a stale Qt capture.
    }
protected:
    bool event(QEvent *e) override {
        if (e->type() == QEvent::Hide || e->type() == QEvent::EnabledChange) cancel();
        if (e->type() == QEvent::TouchBegin || e->type() == QEvent::TouchUpdate ||
            e->type() == QEvent::TouchEnd || e->type() == QEvent::TouchCancel) {
            e->accept(); return true; // Palm/touch never promoted into a brush click.
        }
        if (e->type() == QEvent::TabletPress) {
            auto *t = static_cast<QTabletEvent *>(e);
            if (t->button() == Qt::LeftButton && isEnabled()) begin(tabletPosition(t), true, tabletIdentity(t));
            e->accept(); return true;
        }
        if (e->type() == QEvent::TabletMove || e->type() == QEvent::TabletRelease) { e->accept(); return true; }
        return QToolButton::event(e);
    }
    void keyPressEvent(QKeyEvent *e) override {
        if (keyAction && keyAction(e)) { e->accept(); return; }
        QToolButton::keyPressEvent(e);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->source() != Qt::MouseEventNotSynthesized) { e->accept(); return; }
        if (e->button() == Qt::LeftButton && isEnabled()) begin(e->globalPos(), false, 0);
        e->accept();
    }
    void paintEvent(QPaintEvent *event) override {
        QToolButton::paintEvent(event);
        if (isCheckable() && isChecked()) {
            QPainter painter(this); painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(QColor("#667f90"), 2));
            painter.drawLine(2, 8, 2, height()-8);
        }
    }
    void mouseReleaseEvent(QMouseEvent *e) override { e->accept(); }
    void mouseMoveEvent(QMouseEvent *e) override { e->accept(); }
    bool eventFilter(QObject *watched, QEvent *e) override {
        // Let Qt finish window-level tablet dispatch and clear its implicit
        // target before routing the release between widgets.
        if (!watched->isWidgetType() && (e->type() == QEvent::TabletPress ||
            e->type() == QEvent::TabletMove || e->type() == QEvent::TabletRelease)) return false;
        if (e->type() == QEvent::ApplicationDeactivate ||
            (watched == window() && (e->type() == QEvent::WindowDeactivate || e->type() == QEvent::ScreenChangeInternal)) ||
            (watched == this && e->type() == QEvent::UngrabMouse) ||
            (owned && e->type() == QEvent::TouchCancel)) cancel();
        if (owned && !cancelled && e->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) {
            cancel(); e->accept(); return true;
        }
        // A new stylus contact can synthesize a legitimate click on a
        // standard Qt button before the previous tap's tail timer expires.
        if (!owned && e->type() == QEvent::TabletPress) penTail = false;
        if (penTail && (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonRelease || e->type() == QEvent::MouseMove)) {
            auto *m = static_cast<QMouseEvent *>(e);
            if (m->source() != Qt::MouseEventNotSynthesized) { e->accept(); return true; }
        }
        if (!owned) return false;
        if (cancelled && (e->type() == QEvent::TabletPress || e->type() == QEvent::MouseButtonPress)) {
            finish(false); return false; // a new press begins a new sequence
        }
        bool release = false;
        QPoint global;
        if (pen && (e->type() == QEvent::TabletMove || e->type() == QEvent::TabletRelease || e->type() == QEvent::TabletPress)) {
            auto *t = static_cast<QTabletEvent *>(e);
            if (tabletIdentity(t) != device) { e->accept(); return true; }
            global = tabletPosition(t); release = e->type() == QEvent::TabletRelease;
        } else if (!pen && (e->type() == QEvent::MouseMove || e->type() == QEvent::MouseButtonRelease || e->type() == QEvent::MouseButtonPress)) {
            auto *m = static_cast<QMouseEvent *>(e);
            global = m->globalPos(); release = e->type() == QEvent::MouseButtonRelease && m->button() == Qt::LeftButton;
        } else {
            if (e->type() == QEvent::TabletPress || e->type() == QEvent::TabletMove || e->type() == QEvent::TabletRelease ||
                e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseMove || e->type() == QEvent::MouseButtonRelease) { e->accept(); return true; }
            if (e->type() == QEvent::TouchBegin || e->type() == QEvent::TouchUpdate || e->type() == QEvent::TouchEnd) { e->accept(); return true; }
            return false;
        }
        const QPoint delta = global - origin;
        moved |= delta.manhattanLength() >= 8;
        if (!cancelled && movePreview && moved) movePreview(delta);
        if (release) finish(!cancelled && isEnabled() && isVisible() && rect().contains(mapFromGlobal(global)));
        e->accept(); return true;
    }
private:
    void begin(QPoint global, bool tablet, qint64 id) {
        if (owned || (QApplication::mouseButtons() & ~Qt::LeftButton) ||
            (QWidget::mouseGrabber() && QWidget::mouseGrabber() != this)) return;
        oldFocus = QApplication::focusWidget();
        owned = true; cancelled = false; moved = false; pen = tablet; device = id; origin = global;
        penTail = tablet;
        setDown(true);
        if (!tablet) {
            grabMouse();
            if (QWidget::mouseGrabber() != this) cancel();
        }
    }
    void finish(bool accepted) {
        if (!owned) return;
        const bool activate = accepted && !moved;
        const bool commitMove = !cancelled && moved;
        owned = false; setDown(false);
        if (QWidget::mouseGrabber() == this) releaseMouse();
        if (!cancelled && moveFinished) moveFinished(commitMove);
        if (activate) click();
        if (oldFocus && QApplication::focusWidget() == this && !movePreview) oldFocus->setFocus(Qt::OtherFocusReason);
        QTimer::singleShot(500, this, [this] { if (!owned) penTail = false; });
    }
    bool owned = false, cancelled = false, moved = false, pen = false, penTail = false;
    qint64 device = 0;
    QPoint origin;
    QPointer<QWidget> oldFocus;
};

// A toolbar-owned view of the native preset, independent of palette visibility.
class CurrentBrushIndicator : public ReleaseButton {
public:
    CurrentBrushIndicator(SkritaWorkspace *workspace, KisViewManager *view, QWidget *parent)
        : ReleaseButton(parent), ws(workspace), vm(view) {
        setObjectName(QStringLiteral("skrita_current_brush_indicator"));
        setAccessibleName(tr("Current brush"));
        setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        setIconSize(QSize(36, 36)); setMinimumWidth(148); setMaximumWidth(240);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        SkritaVisual::apply(this);
        setStyleSheet(styleSheet() + QStringLiteral("QToolButton { border-radius:0; }"));
        connect(vm->canvasResourceProvider(), &KisCanvasResourceProvider::sigPaintOpPresetChanged, this, [this] { refresh(); });
        connect(vm->canvasResourceProvider(), &KisCanvasResourceProvider::sigEffectiveCompositeOpChanged, this, [this] { refresh(); });
        connect(ws, &SkritaWorkspace::documentContextChanged, this, [this] { cancel(); refresh(); });
        connect(ws, &SkritaWorkspace::workspaceActiveChanged, this, [this] { cancel(); refresh(); });
        connect(ws, &SkritaWorkspace::cancelInteractions, this, [this] { cancel(); }, Qt::DirectConnection);
        connect(this, &QToolButton::clicked, this, [this] {
            if (!ws || !ws->isActive() || !ws->activeDocument()) return;
            if (auto *action = propertiesAction()) if (action->isEnabled()) {
                if (auto *library = ws->overlayParent()->findChild<QWidget *>(QStringLiteral("skrita_overlay_brush_library"))) library->hide();
                action->trigger();
            }
        });
        refresh();
    }
protected:
    void resizeEvent(QResizeEvent *e) override { ReleaseButton::resizeEvent(e); refresh(); }
private:
    QAction *propertiesAction() const {
        if (!vm) return nullptr;
        if (vm->actionCollection()) if (auto *a = vm->actionCollection()->action(QStringLiteral("skrita_open_brush_properties"))) return a;
        return window()->findChild<QAction *>(QStringLiteral("skrita_open_brush_properties"));
    }
    void refresh() {
        const auto current = ws && ws->activeDocument() && vm ? vm->canvasResourceProvider()->currentPreset() : KisPaintOpPresetSP();
        const QString name = current ? current->name() : tr("No current brush");
        const QString mode = current && vm->canvasResourceProvider()->eraserMode() ? tr(" (Erase)") : QString();
        setProperty("currentBrushName", name);
        setAccessibleName(tr("Current brush: %1%2").arg(name, mode));
        setText(fontMetrics().elidedText(name + mode, Qt::ElideRight, qMax(48, width() - 50)));
        setIcon(current ? QIcon(QPixmap::fromImage(current->thumbnail())) : QIcon());
        setToolTip(current ? tr("Current brush: %1%2\nClick for Brush Properties").arg(name, mode) : name);
    }
    QPointer<SkritaWorkspace> ws;
    QPointer<KisViewManager> vm;
};

struct Entry {
    QJsonObject identity;
    KisPaintOpPresetSP preset;
    ReleaseButton *tile = nullptr;
};

class Palette : public QWidget {
public:
    Palette(SkritaWorkspace *workspace, KisViewManager *view)
        : QWidget(workspace->overlayParent()), ws(workspace), vm(view),
          model(new KisResourceModel(QStringLiteral("paintoppresets"), this)),
          tagModel(new KisTagModel(QStringLiteral("paintoppresets"), this)),
          categoryModel(new KisTagFilterResourceProxyModel(QStringLiteral("paintoppresets"), this)) {
        setWindowFlags(Qt::Widget);
        setAccessibleName(tr("Brush Palette"));
        setMinimumSize(164, 400);
        SkritaVisual::apply(this);
        setStyleSheet(styleSheet() + QStringLiteral(
            "QToolButton,QLineEdit,QComboBox { border-radius:0; }"
            "QToolButton:disabled { color:#929596;background:#e1e2e1;border-color:#c9cbca; }"
            "QComboBox { color:#45484a;background:#f7f7f6;border:1px solid #b8bbbb;padding:3px; }"
            "QComboBox QAbstractItemView { color:#45484a;background:#f7f7f6;selection-background-color:#d3e3ed; }"));
        tagModel->setTagFilter(KisTagModel::ShowActiveTags);
        tagModel->setStorageFilter(KisTagModel::ShowActiveStorages);
        tagModel->sort(KisAllTagsModel::Name);
        categoryModel->setResourceFilter(KisResourceModel::ShowActiveResources);
        categoryModel->setStorageFilter(KisResourceModel::ShowActiveStorages);
        pinnedTags = QSettings().value(QStringLiteral("skrita/brushes/pinnedTagsV1")).toStringList();
        activeTagUrl = QSettings().value(QStringLiteral("skrita/brushes/activeTagV1")).toString();
        model->setResourceFilter(KisResourceModel::ShowActiveResources);
        model->setStorageFilter(KisResourceModel::ShowActiveStorages);
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(4, 3, 4, 3); layout->setSpacing(2);
        auto *header = new QHBoxLayout; header->setSpacing(0);
        auto *grip = button(tr("Move Brush Palette"), tr("Drag to move Brush Palette"));
        grip->setIcon(SkritaVisual::icon(SkritaVisual::Grip));
        header->addWidget(grip);
        grip->movePreview = [this](QPoint delta) {
            if (!moving) { moveStart = pos(); moving = true; }
            QPoint desired = moveStart + delta;
            desired.setX(qBound(0, desired.x(), qMax(0, parentWidget()->width() - width())));
            desired.setY(qBound(0, desired.y(), qMax(0, parentWidget()->height() - height())));
            move(desired);
        };
        grip->moveFinished = [this](bool commit) {
            if (!moving) return;
            if (commit) ws->saveOverlay(QStringLiteral("favourites")); else move(moveStart);
            moving = false;
        };
        auto *close = button(tr("Hide Brush Palette"), tr("Hide Brush Palette; reopen with the Brush Palette toolbar button"));
        close->setIcon(SkritaVisual::icon(SkritaVisual::Close)); header->addWidget(close); layout->addLayout(header);
        connect(close, &QToolButton::clicked, this, [this] { hide(); ws->saveOverlay(QStringLiteral("favourites")); });
        libraryButton = button(tr("Brush Library"), tr("Browse all installed brushes, categories and search"));
        libraryButton->setObjectName(QStringLiteral("skrita_brush_library_button"));
        libraryButton->setIcon(SkritaVisual::icon(SkritaVisual::More));
        libraryButton->setText(tr("Brush Library")); libraryButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        libraryButton->setCheckable(true); layout->addWidget(libraryButton);
        connect(libraryButton, &QToolButton::clicked, this, [this] {
            if (picker && picker->isVisible()) closeLibrary(); else openPicker(-1);
        });
        auto *currentRow = new QHBoxLayout;
        paletteThumbnail = new QLabel(this); paletteThumbnail->setFixedSize(40, 40);
        paletteThumbnail->setObjectName(QStringLiteral("skrita_palette_current_thumbnail"));
        paletteThumbnail->setAccessibleName(tr("Current brush preview")); currentRow->addWidget(paletteThumbnail);
        paletteName = new QLabel(this); paletteName->setWordWrap(true); paletteName->setTextFormat(Qt::PlainText);
        paletteName->setMinimumWidth(0); paletteName->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        paletteName->setFixedHeight(48); paletteName->setObjectName(QStringLiteral("skrita_palette_current_name"));
        paletteName->setAccessibleName(tr("Current brush")); currentRow->addWidget(paletteName, 1); layout->addLayout(currentRow);
        auto *setRow = new QHBoxLayout; setRow->setSpacing(2);
        categoryChooser = new QComboBox(this); categoryChooser->setMinimumHeight(44);
        categoryChooser->setMinimumWidth(0); categoryChooser->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        categoryChooser->setObjectName(QStringLiteral("skrita_brush_categories"));
        categoryChooser->setAccessibleName(tr("Brush set"));
        categoryChooser->setToolTip(tr("Browse favourites and installed Krita tag categories. Pinned categories appear first."));
        setRow->addWidget(categoryChooser, 1);
        pinCategory = button(tr("Pin category"), tr("Pin this Krita tag category beside favourites"));
        pinCategory->setObjectName(QStringLiteral("skrita_pin_brush_category"));
        pinCategory->setText(QStringLiteral("☆")); pinCategory->setCheckable(true); setRow->addWidget(pinCategory);
        layout->addLayout(setRow);
        connect(categoryChooser, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
            activeTagUrl = categoryChooser->itemData(index).toString(); page = 0;
            QSettings().setValue(QStringLiteral("skrita/brushes/activeTagV1"), activeTagUrl);
            rebuildCategory(); sync();
        });
        connect(pinCategory, &QToolButton::clicked, this, [this] {
            const auto tag = activeTagUrl.isEmpty() ? KisTagSP() : tagModel->tagForUrl(activeTagUrl);
            if (!tag || tag->id() < 0) return;
            if (pinnedTags.contains(activeTagUrl)) pinnedTags.removeAll(activeTagUrl); else pinnedTags.append(activeTagUrl);
            QSettings().setValue(QStringLiteral("skrita/brushes/pinnedTagsV1"), pinnedTags);
            refreshCategories(); sync();
        });
        auto *navigation = new QHBoxLayout; navigation->setSpacing(0);
        previousPage = button(tr("Previous brushes"), tr("Previous page in this brush set"));
        previousPage->setObjectName(QStringLiteral("skrita_brush_previous_page"));
        previousPage->setIcon(SkritaVisual::icon(SkritaVisual::Up)); navigation->addWidget(previousPage);
        pageLabel = new QLabel(this); pageLabel->setAlignment(Qt::AlignCenter);
        pageLabel->setObjectName(QStringLiteral("skrita_brush_page")); navigation->addWidget(pageLabel, 1);
        nextPage = button(tr("More brushes"), tr("Next page in this brush set"));
        nextPage->setObjectName(QStringLiteral("skrita_brush_next_page"));
        nextPage->setIcon(SkritaVisual::icon(SkritaVisual::Down)); navigation->addWidget(nextPage);
        layout->addLayout(navigation);
        connect(previousPage, &QToolButton::clicked, this, [this] { if (page > 0) --page; layoutTiles(); });
        connect(nextPage, &QToolButton::clicked, this, [this] { if ((page + 1) * pageCapacity() < visibleEntries().size()) ++page; layoutTiles(); });
        scroll = new QScrollArea(this); scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame); scroll->setMinimumHeight(50);
        scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->viewport()->setPalette(palette()); scroll->viewport()->setBackgroundRole(QPalette::Window); scroll->viewport()->setAutoFillBackground(true);
        auto *content = new QWidget(scroll); SkritaVisual::apply(content); content->setAutoFillBackground(true);
        content->setStyleSheet(content->styleSheet() + QStringLiteral("QToolButton { border-radius:0; } QToolButton:disabled { color:#929596; }"));
        tiles = new QGridLayout(content); tiles->setContentsMargins(0, 0, 0, 0); tiles->setSpacing(2); tiles->setAlignment(Qt::AlignTop | Qt::AlignLeft);
        emptySet = new QLabel(tr("No brushes in this category."), content); emptySet->setWordWrap(true); emptySet->hide();
        scroll->setWidget(content); layout->addWidget(scroll, 1);
        auto *footer = new QHBoxLayout; footer->setSpacing(0);
        auto *add = button(tr("Add brush"), tr("Add an installed brush to favourites")); add->setIcon(SkritaVisual::icon(SkritaVisual::Add)); footer->addWidget(add);
        connect(add, &QToolButton::clicked, this, [this] { openPicker(-1); });
        add->setToolTip(tr("Open Brush Library to add a favourite"));
        removeFavourite = button(tr("Remove brush"), tr("Remove selected favourite (resource is kept)")); removeFavourite->setIcon(SkritaVisual::icon(SkritaVisual::Remove)); footer->addWidget(removeFavourite); layout->addLayout(footer);
        connect(removeFavourite, &QToolButton::clicked, this, [this] {
            if (!activeTagUrl.isEmpty()) return;
            const int index = removalIndex >= 0 ? removalIndex : selectedIndex();
            if (index < 0 || index >= entries.size()) return;
            delete entries[index].tile; entries.removeAt(index);
            removalIndex = -1; save(); sync();
        });
        propertiesButton = button(tr("Brush Properties"), tr("Open Brush Properties; click a selected brush again for the same controls"));
        propertiesButton->setObjectName(QStringLiteral("skrita_brush_properties_button"));
        propertiesButton->setIcon(SkritaVisual::icon(SkritaVisual::Controls));
        propertiesButton->setText(tr("Properties")); propertiesButton->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        auto *propertiesRow = new QHBoxLayout; propertiesRow->setSpacing(0);
        propertiesButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        propertiesRow->addWidget(propertiesButton, 1);
        auto *resizeGrip = button(tr("Resize Brush Palette"), tr("Drag this corner to show more brushes. Arrow keys resize; Shift uses larger steps. Escape cancels a drag."));
        resizeGrip->setObjectName(QStringLiteral("skrita_brush_resize_grip"));
        resizeGrip->setCursor(Qt::SizeFDiagCursor);
        QPixmap gripIcon(24, 24); gripIcon.fill(Qt::transparent);
        { QPainter painter(&gripIcon); painter.setPen(QPen(QColor("#585b5d"), 2));
          for (int n : {6, 12, 18}) painter.drawLine(22-n, 22, 22, 22-n); }
        resizeGrip->setIcon(QIcon(gripIcon)); propertiesRow->addWidget(resizeGrip); layout->addLayout(propertiesRow);
        resizeGrip->movePreview = [this](QPoint delta) {
            if (!resizing) { resizeStart = geometry(); resizing = true; }
            resizePalette(resizeStart.size() + QSize(delta.x(), delta.y()));
        };
        resizeGrip->moveFinished = [this](bool commit) {
            if (!resizing) return;
            if (commit) ws->saveOverlay(QStringLiteral("favourites")); else setGeometry(resizeStart);
            resizing = false;
        };
        resizeGrip->keyAction = [this](QKeyEvent *event) {
            const int step = event->modifiers().testFlag(Qt::ShiftModifier) ? 50 : 10;
            QSize delta;
            switch (event->key()) {
            case Qt::Key_Left: delta = QSize(-step, 0); break;
            case Qt::Key_Right: delta = QSize(step, 0); break;
            case Qt::Key_Up: delta = QSize(0, -step); break;
            case Qt::Key_Down: delta = QSize(0, step); break;
            default: return false;
            }
            resizePalette(size() + delta); ws->saveOverlay(QStringLiteral("favourites")); return true;
        };
        connect(propertiesButton, &QToolButton::clicked, this, [this] { openProperties(); });

        // Independent child overlay. Native chooser retains its tag/search/storage
        // controls, keyboard handling and resource context menus.
        picker = new QWidget(parentWidget()); SkritaVisual::apply(picker); picker->setAutoFillBackground(true);
        // The workspace recognizes this prefix and does not mistake a library
        // raise for the native canvas page taking focus above its overlays.
        picker->setObjectName(QStringLiteral("skrita_overlay_brush_library")); picker->setAccessibleName(tr("Brush Library"));
        picker->setStyleSheet(picker->styleSheet() + QStringLiteral(
            "QToolButton,QLineEdit { border-radius:0; }"
            "QComboBox { color:#45484a;background:#f7f7f6;border:1px solid #b8bbbb;border-radius:0;padding:3px; }"
            "QComboBox QAbstractItemView { color:#45484a;background:#f7f7f6;selection-background-color:#d3e3ed;selection-color:#303a40; }"));
        auto *pickLayout = new QVBoxLayout(picker); pickLayout->setContentsMargins(8, 6, 8, 8);
        auto *libraryHeader = new QHBoxLayout;
        auto *title = new QLabel(tr("Brush Library"), picker); QFont titleFont = title->font(); titleFont.setBold(true); title->setFont(titleFont);
        libraryGrip = new Skrita::PanelGrip(ws, picker, "brush_library", tr("Move Brush Library"));
        libraryHeader->addWidget(libraryGrip);
        libraryHeader->addWidget(title, 1);
        auto *dismiss = button(tr("Close Brush Library"), tr("Close Brush Library"));
        dismiss->setIcon(SkritaVisual::icon(SkritaVisual::Close)); libraryHeader->addWidget(dismiss); pickLayout->addLayout(libraryHeader);
        connect(dismiss, &QToolButton::clicked, this, [this] { closeLibrary(); });
        auto *libraryCurrentRow = new QHBoxLayout;
        currentThumbnail = new QLabel(picker); currentThumbnail->setFixedSize(48, 48); currentThumbnail->setAccessibleName(tr("Current brush preview"));
        libraryCurrentRow->addWidget(currentThumbnail);
        currentName = new QLabel(picker); currentName->setWordWrap(true); currentName->setTextFormat(Qt::PlainText);
        currentName->setAccessibleName(tr("Current brush")); libraryCurrentRow->addWidget(currentName, 1); pickLayout->addLayout(libraryCurrentRow);
        libraryHint = new QLabel(tr("Click a brush to use it. Click it again or double-click for properties."), picker);
        libraryHint->setWordWrap(true); pickLayout->addWidget(libraryHint);
        chooser = new KisPresetChooser(picker); chooser->setObjectName(QStringLiteral("skrita_library_chooser"));
        chooser->setAccessibleName(tr("Installed brushes")); chooser->setIconSize(56);
        chooser->setViewModeToThumbnail(); chooser->showTaggingBar(true);
        chooser->itemChooser()->showStorageBtn(true);
        chooser->itemChooser()->itemView()->setAccessibleName(tr("Installed brush thumbnails"));
        for (auto *combo : chooser->findChildren<QComboBox *>()) {
            combo->setMinimumHeight(44); combo->setAccessibleName(tr("Brush categories and tags"));
        }
        for (auto *search : chooser->findChildren<QLineEdit *>()) {
            search->setMinimumHeight(44); search->setAccessibleName(tr("Search installed brushes"));
        }
        pickLayout->addWidget(chooser, 1);
        // resourceSelected also fires on filtering and programmatic sync, so it
        // must never apply a brush. resourceClicked is the native release action.
        connect(chooser, &KisPresetChooser::resourceClicked, this, [this](KoResourceSP resource) { useInstalled(resource, true); });
        connect(chooser->itemChooser()->itemView(), &QAbstractItemView::doubleClicked, this, [this] { useInstalled(chooser->currentResource(), true); });
        connect(chooser->itemChooser()->itemView(), &QAbstractItemView::activated, this, [this] { useInstalled(chooser->currentResource(), false); });
        auto *libraryFooter = new QHBoxLayout;
        addFavourite = button(tr("Add to favourites"), tr("Pin the selected installed brush to the compact favourites strip"));
        addFavourite->setObjectName(QStringLiteral("skrita_add_brush_favourite"));
        addFavourite->setIcon(SkritaVisual::icon(SkritaVisual::Add)); addFavourite->setText(tr("Add to favourites"));
        addFavourite->setToolButtonStyle(Qt::ToolButtonTextBesideIcon); libraryFooter->addWidget(addFavourite, 1);
        connect(addFavourite, &QToolButton::clicked, this, [this] { acceptPicker(); });
        libraryProperties = button(tr("Brush Properties"), tr("Open properties for the current brush"));
        libraryProperties->setIcon(SkritaVisual::icon(SkritaVisual::Controls)); libraryProperties->setText(tr("Properties"));
        libraryProperties->setToolButtonStyle(Qt::ToolButtonTextBesideIcon); libraryFooter->addWidget(libraryProperties);
        connect(libraryProperties, &QToolButton::clicked, this, [this] { openProperties(); });
        pickLayout->addLayout(libraryFooter);
        libraryPin = button(tr("Pin category to Palette"), tr("Show this complete Krita tag category in Brush Palette and keep it pinned beside favourites"));
        libraryPin->setObjectName(QStringLiteral("skrita_pin_library_category"));
        libraryPin->setText(tr("Pin category to Palette")); libraryPin->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        libraryPin->setIcon(SkritaVisual::icon(SkritaVisual::Add)); pickLayout->addWidget(libraryPin);
        connect(libraryPin, &QToolButton::clicked, this, [this] {
            const auto tag = chooser->itemChooser()->tagFilterModel()->currentTagFilter();
            if (!tag || tag->id() < 0 || !editable()) return;
            if (!pinnedTags.contains(tag->url())) pinnedTags.append(tag->url());
            QSettings().setValue(QStringLiteral("skrita/brushes/pinnedTagsV1"), pinnedTags);
            refreshCategories(); categoryChooser->setCurrentIndex(categoryChooser->findData(tag->url()));
            sync(); closeLibrary();
        });
        connect(chooser->itemChooser()->tagFilterModel(), &KisTagFilterResourceProxyModel::afterFilterChanged,
                this, [this] { updateLibraryPin(); });
        picker->hide();
        status = new QLabel(this); status->setWordWrap(true); status->setAccessibleName(tr("Brush mode")); layout->addWidget(status);
        load();
        auto refresh = [this] { queueResourceRefresh(); };
        connect(model, &QAbstractItemModel::modelReset, this, refresh);
        connect(model, &QAbstractItemModel::dataChanged, this, refresh);
        connect(model, &QAbstractItemModel::rowsInserted, this, refresh);
        connect(model, &QAbstractItemModel::rowsRemoved, this, refresh);
        for (auto *source : {static_cast<QAbstractItemModel *>(tagModel), static_cast<QAbstractItemModel *>(categoryModel)}) {
            connect(source, &QAbstractItemModel::modelReset, this, refresh);
            connect(source, &QAbstractItemModel::dataChanged, this, refresh);
            connect(source, &QAbstractItemModel::rowsInserted, this, refresh);
            connect(source, &QAbstractItemModel::rowsRemoved, this, refresh);
            connect(source, &QAbstractItemModel::layoutChanged, this, refresh);
        }
        refreshCategories(); rebuildCategory(); sync();
        connect(vm->canvasResourceProvider(), &KisCanvasResourceProvider::sigPaintOpPresetChanged, this, [this] { sync(); });
        connect(vm->canvasResourceProvider(), &KisCanvasResourceProvider::sigNodeChanged, this, [this] { sync(); });
        connect(vm->canvasResourceProvider(), &KisCanvasResourceProvider::sigEffectiveCompositeOpChanged, this, [this] { sync(); });
        connect(ws, &SkritaWorkspace::cancelInteractions, this, [this] { cancelInteractions(); }, Qt::DirectConnection);
        connect(ws, &SkritaWorkspace::documentContextChanged, this, [this] { cancelInteractions(); sync(); });
        connect(ws, &SkritaWorkspace::workspaceActiveChanged, this, [this] { cancelInteractions(); sync(); });
        qApp->installEventFilter(this);
    }
    ~Palette() override {
        qApp->removeEventFilter(this);
        disconnect(model, nullptr, this, nullptr);
        if (vm) disconnect(vm->canvasResourceProvider(), nullptr, this, nullptr);
        if (ws) disconnect(ws, nullptr, this, nullptr);
        libraryFocus.clear(); cancelInteractions(); delete picker.data();
    }
    void integrationReady() { ready = true; sync(); QTimer::singleShot(0, this, [this] { sync(); }); }
protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (event->type() == QEvent::ApplicationDeactivate ||
            (watched == window() && event->type() == QEvent::ScreenChangeInternal)) cancelInteractions();
        if (watched == window() && event->type() == QEvent::WindowDeactivate) {
            // Native category/storage menus are popup windows. Let them finish;
            // opening one must not close its owning library underneath it.
            QTimer::singleShot(0, this, [this] {
                if (!window()->isActiveWindow() && !QApplication::activePopupWidget()) cancelInteractions();
            });
        }
        if (picker && picker->isVisible() && watched != picker && event->type() == QEvent::ZOrderChange) {
            auto *sibling = qobject_cast<QWidget *>(watched);
            if (sibling && sibling->parentWidget() == parentWidget() && !libraryRaiseQueued) {
                libraryRaiseQueued = true;
                QTimer::singleShot(0, this, [this] {
                    libraryRaiseQueued = false;
                    if (picker && picker->isVisible()) picker->raise();
                });
            }
        }
        if (picker && watched == picker && event->type() == QEvent::Hide) libraryButton->setChecked(false);
        if (scroll && watched == scroll->viewport() && event->type() == QEvent::Resize) queueTileLayout();
        if (watched == parentWidget() && event->type() == QEvent::Resize) {
            if (resizing) cancelInteractions();
            if (picker && picker->isVisible()) positionPicker();
        }
        if (picker && picker->isVisible() && !QApplication::activePopupWidget() && event->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            closeLibrary(); event->accept(); return true;
        }
        return false;
    }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this); painter.fillRect(rect(), palette().color(QPalette::Window));
        painter.setPen(QColor("#b4b7b7")); painter.drawRect(rect().adjusted(0, 0, -1, -1));
    }
    void resizeEvent(QResizeEvent *e) override {
        QWidget::resizeEvent(e); positionPicker(); queueTileLayout();
    }
    void showEvent(QShowEvent *e) override {
        QWidget::showEvent(e);
        if (auto *toggle = findChild<QAction *>(QStringLiteral("skrita_toggle_favourites"))) toggle->setChecked(true);
        queueTileLayout();
    }
    void hideEvent(QHideEvent *e) override {
        cancelInteractions(false);
        if (auto *toggle = findChild<QAction *>(QStringLiteral("skrita_toggle_favourites"))) toggle->setChecked(false);
        QWidget::hideEvent(e);
    }
private:
    ReleaseButton *button(const QString &name, const QString &tip) {
        auto *b = new ReleaseButton(this); b->setIconSize(QSize(22,22)); b->setAccessibleName(name); b->setToolTip(tip); return b;
    }
    bool editable() const { return ready && ws && vm && ws->isActive() && ws->activeDocument() && vm->activeNode() && vm->activeNode()->isEditable(); }
    void cancelInteractions(bool dismissLibrary = true) {
        for (auto *b : findChildren<QToolButton *>()) if (auto *safe = dynamic_cast<ReleaseButton *>(b)) safe->cancel();
        if (picker) for (auto *b : picker->findChildren<QToolButton *>()) if (auto *safe = dynamic_cast<ReleaseButton *>(b)) safe->cancel();
        if (moving) { move(moveStart); moving = false; }
        if (resizing) { setGeometry(resizeStart); resizing = false; }
        if (dismissLibrary) closeLibrary();
    }
    static QJsonObject identity(KisPaintOpPresetSP p) {
        return {{"md5", p->md5Sum()}, {"filename", p->filename()}, {"resource_name", p->name()}, {"paintop_id", p->paintOp().id()}, {"replacement", true}};
    }
    KisPaintOpPresetSP lookup(const QJsonObject &id) const {
        for (const QString &key : {QStringLiteral("md5"), QStringLiteral("filename"), QStringLiteral("resource_name")}) {
            const QString value = id.value(key).toString(); if (value.isEmpty()) continue;
            QVector<KisPaintOpPresetSP> matches;
            for (int row = 0; row < model->rowCount(); ++row) {
                auto p = model->resourceForIndex(model->index(row, 0)).dynamicCast<KisPaintOpPreset>();
                if (model->data(model->index(row, 0), Qt::UserRole + KisAbstractResourceModel::BrokenStatus).toBool()) continue;
                if (!p || !p->valid() || p->paintOp().id() != id.value("paintop_id").toString()) continue;
                const QString candidate = key == "md5" ? p->md5Sum() : key == "filename" ? p->filename() : p->name();
                if (candidate == value) matches.append(p);
            }
            if (matches.size() == 1) return matches.first();
            if (matches.size() > 1) {
                if (key == "md5") return matches.first(); // identical content, engine and active state
                QVector<KisPaintOpPresetSP> shipped;
                for (const auto &p : matches) if (p->storageLocation().endsWith(QStringLiteral("Krita_4_Default_Resources.bundle"))) shipped.append(p);
                if (shipped.size() == 1) return shipped.first();
                return {}; // Never choose an arbitrary name/filename duplicate.
            }
        }
        return {};
    }
    void load() {
        QSettings settings;
        QJsonArray list;
        QFile inventory(QStringLiteral(":/skrita/brushes/presets.json"));
        QJsonObject inventoryObject;
        if (inventory.open(QIODevice::ReadOnly)) inventoryObject = QJsonDocument::fromJson(inventory.readAll()).object();
        defaultRole = inventoryObject.value("default_role").toString();
        initialOpacity = inventoryObject.value("initial_opacity_percent").toDouble(100) / 100.0;
        if (settings.contains(QStringLiteral("skrita/brushes/favouritesV1"))) {
            list = QJsonDocument::fromJson(settings.value(QStringLiteral("skrita/brushes/favouritesV1")).toByteArray()).array();
        } else {
            list = inventoryObject.value("presets").toArray();
        }
        for (const auto &value : list) if (value.isObject()) append(value.toObject());
        resolve(); sync();
    }
    void save() {
        QJsonArray list; for (const auto &e : entries) list.append(e.identity);
        QSettings settings; settings.setValue(QStringLiteral("skrita/brushes/favouritesV1"), QJsonDocument(list).toJson(QJsonDocument::Compact));
    }
    bool leaveFillForBrush() {
        auto manager = vm->toolManager();
        if (manager->activeToolId() != QStringLiteral("KritaFill/KisToolFill")) return false;
        manager->switchToolRequested(QStringLiteral("KritaShape/KisToolBrush"));
        return true;
    }
    Entry makeEntry(QJsonObject id, KisPaintOpPresetSP preset = {}) {
        Entry entry; entry.identity = id; entry.preset = preset;
        entry.tile = button(id.value("role").toString().replace('_', ' '), QString());
        entry.tile->setObjectName(QStringLiteral("skrita_brush_tile"));
        entry.tile->setFixedSize(48, 48); entry.tile->setCheckable(true); entry.tile->setIconSize(QSize(40, 40));
        entry.tile->hide();
        auto *tile = entry.tile;
        connect(tile, &QToolButton::clicked, this, [this, tile] {
            auto &list = visibleEntries();
            for (int i = 0; i < list.size(); ++i) if (list[i].tile == tile) {
                if (!editable()) { sync(); return; }
                auto &selected = list[i];
                removalIndex = activeTagUrl.isEmpty() ? i : -1;
                if (!selected.preset) { if (activeTagUrl.isEmpty()) openPicker(i); sync(); return; }
                auto preset = installed(selected.preset); if (!preset) { queueResourceRefresh(); return; }
                const QJsonObject id = selected.identity;
                const bool wasFilling = leaveFillForBrush();
                const auto current = vm->canvasResourceProvider()->currentPreset();
                if (current && current->resourceId() == preset->resourceId()) {
                    sync();
                    if (!wasFilling) openProperties();
                    return;
                }
                vm->paintOpBox()->resourceSelected(preset);
                QSettings settings;
                const QString key = QStringLiteral("skrita/brushes/initialized/") + id.value("role").toString();
                if (!id.value("replacement").toBool() && !settings.value(key, false).toBool()) {
                    vm->canvasResourceProvider()->setSize(id.value("initial_size_px").toDouble()); settings.setValue(key, true);
                }
                sync(); return;
            }
        });
        return entry;
    }
    void append(QJsonObject id) {
        auto entry = makeEntry(id); entry.tile->setProperty("brushFavourite", true);
        entries.append(entry); queueTileLayout();
    }
    void resolve() {
        for (auto &e : entries) {
            e.preset = lookup(e.identity);
            QString label = e.identity.value("role").toString().replace('_', ' ');
            if (label.isEmpty()) label = e.identity.value("resource_name").toString();
            e.tile->setAccessibleName(label);
            e.tile->setIcon(e.preset ? QIcon(QPixmap::fromImage(e.preset->thumbnail())) : QIcon());
            e.tile->setToolTip(e.preset ? tr("%1\n%2\nClick again or double-click for Brush Properties").arg(label, e.preset->name()) : tr("%1 — unavailable; choose replacement").arg(label));
            e.tile->setText(e.preset ? QString() : QStringLiteral("?"));
        }
    }
    int selectedIndex() const {
        if (!vm || !vm->canvasResourceProvider()) return -1;
        auto current = vm->canvasResourceProvider()->currentPreset();
        if (!current) return -1;
        for (int i = 0; i < entries.size(); ++i) if (entries[i].preset && entries[i].preset->resourceId() == current->resourceId()) return i;
        return -1;
    }
    void sync() {
        // Apply the inventory default once on the first editable workspace entry.
        QSettings settings;
        const QString setupKey = QStringLiteral("skrita/brushes/defaultInitializedV1");
        if (editable() && !initializing && !settings.value(setupKey, false).toBool()) {
            for (const auto &entry : entries) if (entry.identity.value("role").toString() == defaultRole && entry.preset) {
                initializing = true;
                settings.setValue(setupKey, true); // resourceSelected emits synchronously
                vm->paintOpBox()->resourceSelected(entry.preset);
                if (!entry.identity.value("replacement").toBool()) {
                    vm->canvasResourceProvider()->setSize(entry.identity.value("initial_size_px").toDouble());
                    vm->canvasResourceProvider()->setOpacity(initialOpacity);
                    settings.setValue(QStringLiteral("skrita/brushes/initialized/") + defaultRole, true);
                }
                initializing = false; break;
            }
        }
        const auto currentPreset = vm && ws->activeDocument() ? vm->canvasResourceProvider()->currentPreset() : KisPaintOpPresetSP();
        const QString currentText = currentPreset ? tr("Current: %1").arg(currentPreset->name()) : tr("No current brush");
        paletteName->setText(currentText); paletteName->setToolTip(currentText); paletteName->setAccessibleName(currentText);
        paletteThumbnail->setPixmap(currentPreset ? QPixmap::fromImage(currentPreset->thumbnail()).scaled(40, 40, Qt::KeepAspectRatio, Qt::SmoothTransformation) : QPixmap());
        paletteThumbnail->setToolTip(currentText);
        status->setText(vm && vm->canvasResourceProvider()->eraserMode() ? tr("Erase") : QString());
        status->setToolTip(tr("Temporary eraser mode (E)"));
        status->setVisible(!status->text().isEmpty());
        const bool canEdit = editable();
        libraryButton->setEnabled(canEdit);
        const auto action = propertiesAction();
        if (action && action != observedProperties) {
            observedProperties = action;
            connect(action, &QAction::changed, this, [this] { sync(); });
        }
        propertiesButton->setEnabled(canEdit && action && action->isEnabled());
        if (picker) {
            libraryProperties->setEnabled(propertiesButton->isEnabled());
            updateLibraryPin();
            addFavourite->setEnabled(canEdit);
            const auto current = vm ? vm->canvasResourceProvider()->currentPreset() : KisPaintOpPresetSP();
            currentName->setText(current ? tr("Current brush: %1").arg(current->name()) : tr("No current brush"));
            currentThumbnail->setPixmap(current ? QPixmap::fromImage(current->thumbnail()).scaled(48, 48, Qt::KeepAspectRatio, Qt::SmoothTransformation) : QPixmap());
            // Updating highlight must not change filters or apply a hidden brush.
            if (current && picker->isVisible()) chooser->setCurrentResource(current);
        }
        const int selected = selectedIndex();
        removeFavourite->setEnabled(canEdit && activeTagUrl.isEmpty() && (removalIndex >= 0 || selected >= 0));
        for (int i = 0; i < entries.size(); ++i) {
            entries[i].tile->setEnabled(editable());
            entries[i].tile->setChecked(i == selected);
            entries[i].tile->setText(entries[i].preset ? QString() : QStringLiteral("?"));
        }
        for (auto &entry : categoryEntries) {
            entry.tile->setEnabled(canEdit);
            entry.tile->setChecked(currentPreset && entry.preset && currentPreset->resourceId() == entry.preset->resourceId());
        }
        const auto tag = activeTagUrl.isEmpty() ? KisTagSP() : tagModel->tagForUrl(activeTagUrl);
        pinCategory->setEnabled(tag && tag->id() >= 0);
        const bool pinned = pinnedTags.contains(activeTagUrl);
        pinCategory->setChecked(pinned); pinCategory->setText(pinned ? QStringLiteral("★") : QStringLiteral("☆"));
        pinCategory->setToolTip(!pinCategory->isEnabled() ? tr("Choose a Krita tag category to pin. Favourites and All are always available.") :
                                pinned ? tr("Unpin this category (brushes remain installed)") : tr("Pin this Krita tag category beside favourites"));
        pinCategory->setAccessibleName(pinned ? tr("Unpin category") : tr("Pin category"));
        layoutTiles();
    }
    void updateLibraryPin() {
        if (!picker || !libraryPin || !chooser) return;
        const auto tag = chooser->itemChooser()->tagFilterModel()->currentTagFilter();
        libraryPin->setEnabled(editable() && tag && tag->id() >= 0 && tagModel->indexForTag(tag).isValid());
        libraryPin->setToolTip(libraryPin->isEnabled() ? tr("Pin the complete %1 category to Brush Palette").arg(tag->name()) :
                              tr("Choose a Krita tag category in the library to pin it to Brush Palette"));
    }
    QVector<Entry> &visibleEntries() { return activeTagUrl.isEmpty() ? entries : categoryEntries; }
    int tileColumns() const { return scroll ? qMax(1, (scroll->viewport()->width() + 2) / 50) : 2; }
    int pageCapacity() const { return tileColumns() * (scroll ? qMax(1, (scroll->viewport()->height() + 2) / 50) : 1); }
    void queueTileLayout() {
        if (tileLayoutQueued) return;
        tileLayoutQueued = true;
        QTimer::singleShot(0, this, [this] { tileLayoutQueued = false; layoutTiles(); });
    }
    void layoutTiles() {
        if (!tiles || !scroll || !pageLabel) return;
        auto &list = visibleEntries();
        const int capacity = pageCapacity(), columns = tileColumns();
        const int pages = qMax(1, (list.size() + capacity - 1) / capacity);
        page = qBound(0, page, pages - 1);
        const int begin = page * capacity, end = qMin(list.size(), begin + capacity);
        QSet<QWidget *> visible;
        for (int i = begin; i < end; ++i) visible.insert(list[i].tile);
        while (auto *item = tiles->takeAt(0)) delete item;
        for (auto &entry : entries) if (!visible.contains(entry.tile)) entry.tile->hide();
        for (auto &entry : categoryEntries) if (!visible.contains(entry.tile)) entry.tile->hide();
        emptySet->hide();
        for (int i = begin; i < end; ++i) {
            tiles->addWidget(list[i].tile, (i-begin)/columns, (i-begin)%columns); list[i].tile->show();
        }
        if (list.isEmpty()) { tiles->addWidget(emptySet, 0, 0, 1, columns); emptySet->show(); }
        pageLabel->setText(tr("%1 / %2").arg(page + 1).arg(pages));
        pageLabel->setAccessibleName(tr("Brush page %1 of %2; %3 brushes").arg(page + 1).arg(pages).arg(list.size()));
        pageLabel->setToolTip(pageLabel->accessibleName());
        setProperty("brushPage", page); setProperty("brushPageCapacity", capacity); setProperty("brushSetCount", list.size());
        previousPage->setEnabled(page > 0); nextPage->setEnabled(page + 1 < pages);
        previousPage->setToolTip(page > 0 ? tr("Previous page in %1").arg(categoryChooser->currentText()) : tr("First page — no previous brushes"));
        nextPage->setToolTip(page + 1 < pages ? tr("Next page in %1").arg(categoryChooser->currentText()) : tr("Last page — no more brushes"));
    }
    void resizePalette(QSize desired) {
        if (!parentWidget()) return;
        // Keep the full minimum target size reachable even after a palette has
        // been moved against the right or bottom edge of a smaller viewport.
        move(qMin(x(), qMax(0, parentWidget()->width() - minimumWidth())),
             qMin(y(), qMax(0, parentWidget()->height() - minimumHeight())));
        const QSize available(qMax(1, parentWidget()->width() - x()), qMax(1, parentWidget()->height() - y()));
        resize(desired.expandedTo(minimumSize()).boundedTo(available));
        queueTileLayout();
    }
    void refreshCategories() {
        const QSignalBlocker blocker(categoryChooser);
        categoryChooser->clear(); categoryChooser->addItem(tr("Favourites"), QString());
        QSet<QString> added;
        auto addTag = [this, &added](const KisTagSP &tag, bool pinned) {
            if (!tag || !tag->valid() || added.contains(tag->url())) return;
            added.insert(tag->url());
            categoryChooser->addItem((pinned ? tr("★ %1") : tr("%1")).arg(tag->name()), tag->url());
        };
        // Keep unresolved pins in settings: re-enabling a bundle restores them.
        for (const auto &url : pinnedTags) {
            const auto tag = tagModel->tagForUrl(url);
            if (tag && tagModel->indexForTag(tag).isValid()) addTag(tag, true);
        }
        for (int row = 0; row < tagModel->rowCount(); ++row) addTag(tagModel->tagForIndex(tagModel->index(row, 0)), false);
        int selected = categoryChooser->findData(activeTagUrl);
        if (selected < 0) { activeTagUrl.clear(); selected = 0; page = 0; }
        categoryChooser->setCurrentIndex(selected);
    }
    void rebuildCategory() {
        for (auto &entry : categoryEntries) delete entry.tile;
        categoryEntries.clear();
        if (activeTagUrl.isEmpty()) return;
        const auto tag = activeTagUrl.isEmpty() ? KisTagSP() : tagModel->tagForUrl(activeTagUrl);
        if (!tag || !tagModel->indexForTag(tag).isValid()) { activeTagUrl.clear(); page = 0; return; }
        rebuildingCategory = true;
        categoryModel->setTagFilter(tag);
        QSet<int> added;
        for (int row = 0; row < categoryModel->rowCount(); ++row) {
            const auto index = categoryModel->index(row, 0);
            if (categoryModel->data(index, Qt::UserRole + KisAbstractResourceModel::BrokenStatus).toBool()) continue;
            auto preset = categoryModel->resourceForIndex(index).dynamicCast<KisPaintOpPreset>();
            if (!preset || !preset->valid() || added.contains(preset->resourceId())) continue;
            added.insert(preset->resourceId());
            auto entry = makeEntry(identity(preset), preset);
            entry.tile->setAccessibleName(preset->name()); entry.tile->setToolTip(tr("%1\nClick again for Brush Properties").arg(preset->name()));
            entry.tile->setIcon(QIcon(QPixmap::fromImage(preset->thumbnail()))); categoryEntries.append(entry);
        }
        rebuildingCategory = false;
    }
    void queueResourceRefresh() {
        if (resourceRefreshQueued || rebuildingCategory) return;
        resourceRefreshQueued = true;
        QTimer::singleShot(0, this, [this] {
            resourceRefreshQueued = false; resolve(); refreshCategories(); rebuildCategory(); sync();
        });
    }
    QAction *propertiesAction() const {
        if (!vm) return nullptr;
        if (vm->actionCollection()) {
            if (auto *a = vm->actionCollection()->action(QStringLiteral("skrita_open_brush_properties"))) return a;
        }
        return window()->findChild<QAction *>(QStringLiteral("skrita_open_brush_properties"));
    }
    void openProperties() {
        if (!editable()) return;
        if (auto *action = propertiesAction()) if (action->isEnabled()) {
            closeLibrary(); action->trigger();
        }
    }
    void closeLibrary() {
        const bool hadFocus = picker && (QApplication::focusWidget() == picker || picker->isAncestorOf(QApplication::focusWidget()));
        if (picker) picker->hide();
        if (libraryButton) libraryButton->setChecked(false);
        if (hadFocus && libraryFocus && libraryFocus->isVisible() && libraryFocus->isEnabled()) {
            libraryFocus->setFocus(Qt::OtherFocusReason);
        }
    }
    KisPaintOpPresetSP installed(KoResourceSP resource) const {
        auto p = resource.dynamicCast<KisPaintOpPreset>();
        if (!p || !p->valid()) return {};
        // Keep the exact database resource when names/content collide. Persisted
        // favourites still use portable content/filename/name/engine identities.
        for (int row = 0; row < model->rowCount(); ++row) {
            const auto idx = model->index(row, 0);
            if (model->data(idx, Qt::UserRole + KisAbstractResourceModel::BrokenStatus).toBool()) continue;
            auto candidate = model->resourceForIndex(idx).dynamicCast<KisPaintOpPreset>();
            if (candidate && candidate->valid() && candidate->resourceId() == p->resourceId() &&
                candidate->paintOp().id() == p->paintOp().id()) return candidate;
        }
        return {};
    }
    void useInstalled(KoResourceSP resource, bool repeatProperties) {
        if (!editable() || !picker || !picker->isVisible()) return;
        auto p = installed(resource); if (!p) return;
        const bool wasFilling = leaveFillForBrush();
        const auto current = vm->canvasResourceProvider()->currentPreset();
        if (current && current->resourceId() == p->resourceId()) {
            if (repeatProperties && !wasFilling) openProperties();
        } else vm->paintOpBox()->resourceSelected(p);
        sync();
    }
    void openPicker(int index) {
        if (!editable() || !picker) { libraryButton->setChecked(false); return; }
        replacement = index;
        libraryFocus = QApplication::focusWidget();
        libraryHint->setText(index >= 0 ? tr("Choose a replacement, then click Replace favourite. Clicking a brush also selects it for drawing.") :
                            tr("Click a brush to use it. Click it again or double-click for properties."));
        addFavourite->setText(index >= 0 ? tr("Replace favourite") : tr("Add to favourites"));
        addFavourite->setAccessibleName(addFavourite->text());
        if (auto current = vm->canvasResourceProvider()->currentPreset()) chooser->setCurrentResource(current);
        sync(); positionPicker(); picker->show(); picker->raise(); libraryButton->setChecked(true);
        chooser->itemChooser()->itemView()->setFocus(Qt::OtherFocusReason);
    }
    void positionPicker() {
        if (!picker || !parentWidget()) return;
        // Sibling child overlay: no popup/tool window or canvas reparenting.
        const QSize size(qMin(420, parentWidget()->width()), qMin(560, parentWidget()->height()));
        picker->resize(size);
        const int right = x() + width() + 8;
        const int left = x() - size.width() - 8;
        const int desiredX = right + size.width() <= parentWidget()->width() ? right : (left >= 0 ? left : right);
        libraryGrip->place(QPoint(desiredX, y()));
    }
    void acceptPicker() {
        if (!picker) return;
        if (!editable()) { closeLibrary(); return; }
        auto p = installed(chooser->currentResource()); if (!p) return;
        auto id = identity(p);
        if (replacement >= 0 && replacement < entries.size()) {
            id.insert("role", entries[replacement].identity.value("role"));
            entries[replacement].identity = id;
        } else {
            for (const auto &entry : entries) if (entry.preset && entry.preset->resourceId() == p->resourceId()) {
                libraryHint->setText(tr("This brush is already in favourites.")); return;
            }
            append(id);
        }
        save(); resolve(); replacement = -1;
        addFavourite->setText(tr("Add to favourites")); addFavourite->setAccessibleName(addFavourite->text());
        libraryHint->setText(tr("Added to favourites. Keep browsing or close the library to draw.")); sync();
    }
    QPointer<SkritaWorkspace> ws;
    QPointer<KisViewManager> vm;
    KisResourceModel *model;
    KisTagModel *tagModel;
    KisTagFilterResourceProxyModel *categoryModel;
    QComboBox *categoryChooser = nullptr;
    ReleaseButton *pinCategory = nullptr;
    ReleaseButton *previousPage = nullptr;
    ReleaseButton *nextPage = nullptr;
    ReleaseButton *removeFavourite = nullptr;
    QScrollArea *scroll = nullptr;
    QLabel *pageLabel = nullptr;
    QLabel *emptySet = nullptr;
    QLabel *paletteThumbnail = nullptr;
    QLabel *paletteName = nullptr;
    QStringList pinnedTags;
    QString activeTagUrl;
    QVector<Entry> categoryEntries;
    int page = 0;
    bool tileLayoutQueued = false;
    bool resourceRefreshQueued = false;
    bool rebuildingCategory = false;
    bool resizing = false;
    QRect resizeStart;
    QGridLayout *tiles = nullptr;
    // Sibling overlay may be deleted before the favourites during window teardown.
    Skrita::PanelGrip *libraryGrip = nullptr;
    QPointer<QWidget> picker;
    QPointer<KisPresetChooser> chooser;
    ReleaseButton *libraryButton = nullptr;
    ReleaseButton *propertiesButton = nullptr;
    QPointer<ReleaseButton> addFavourite;
    QPointer<ReleaseButton> libraryProperties;
    QPointer<ReleaseButton> libraryPin;
    QPointer<QLabel> currentThumbnail;
    QPointer<QLabel> currentName;
    QPointer<QLabel> libraryHint;
    QPointer<QWidget> libraryFocus;
    QPointer<QAction> observedProperties;
    QLabel *status = nullptr;
    QString defaultRole;
    qreal initialOpacity = 1.0;
    bool libraryRaiseQueued = false;
    bool initializing = false;
    bool ready = false;
    QVector<Entry> entries;
    int replacement = -1;
    int removalIndex = -1;
    bool moving = false;
    QPoint moveStart;
};
} // namespace

QWidget *createSkritaBrushPalette(SkritaWorkspace *workspace, KisViewManager *view)
{
    if (!workspace || !view || !workspace->overlayParent() || !view->canvasResourceProvider() || !view->paintOpBox()) return nullptr;
    auto *palette = new Palette(workspace, view);
    auto *toggle = new QAction(QObject::tr("Brush Palette"), palette);
    toggle->setObjectName(QStringLiteral("skrita_toggle_favourites"));
    toggle->setToolTip(QObject::tr("Show or hide Brush Palette — favourites and pinned Krita categories"));
    toggle->setCheckable(true);
    if (!workspace->registerOverlay(QStringLiteral("favourites"), palette, QRect(8, 64, 164, 508), toggle)) {
        delete palette; return nullptr;
    }
    palette->integrationReady();
    return palette;
}

QWidget *createSkritaCurrentBrushIndicator(SkritaWorkspace *workspace, KisViewManager *view, QWidget *parent)
{
    if (!workspace || !view || !parent || !view->canvasResourceProvider()) return nullptr;
    return new CurrentBrushIndicator(workspace, view, parent);
}
