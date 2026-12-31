// SPDX-License-Identifier: GPL-2.0-or-later
#include "SkritaBrushPalette.h"
#include "PaletteStyle.h"
#include "../SkritaWorkspace.h"
#include <KisViewManager.h>
#include <KisResourceModel.h>
#include <kis_canvas_resource_provider.h>
#include <kis_paintop_box.h>
#include <kis_paintop_preset.h>
#include <kis_preset_chooser.h>
#include <kis_node.h>
#include <QAction>
#include <QApplication>
#include <QEvent>
#include <QFile>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QKeyEvent>
#include <QHideEvent>
#include <QScrollBar>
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
    ~ReleaseButton() override { movePreview = {}; moveFinished = {}; finish(false); }
    std::function<void(QPoint)> movePreview;
    std::function<void(bool)> moveFinished;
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
        if (e->type() == QEvent::ApplicationDeactivate ||
            (watched == window() && (e->type() == QEvent::WindowDeactivate || e->type() == QEvent::ScreenChangeInternal)) ||
            (watched == this && e->type() == QEvent::UngrabMouse) ||
            (owned && e->type() == QEvent::TouchCancel)) cancel();
        if (owned && !cancelled && e->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) {
            cancel(); e->accept(); return true;
        }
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
        grabMouse();
        if (QWidget::mouseGrabber() != this) cancel();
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

struct Entry {
    QJsonObject identity;
    KisPaintOpPresetSP preset;
    ReleaseButton *tile = nullptr;
};

class Palette : public QWidget {
public:
    Palette(SkritaWorkspace *workspace, KisViewManager *view)
        : QWidget(workspace->overlayParent()), ws(workspace), vm(view),
          model(new KisResourceModel(QStringLiteral("paintoppresets"), this)) {
        setWindowFlags(Qt::Widget);
        setAccessibleName(tr("Favourite brushes"));
        SkritaVisual::apply(this);
        model->setResourceFilter(KisResourceModel::ShowActiveResources);
        model->setStorageFilter(KisResourceModel::ShowActiveStorages);
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(4, 3, 4, 3); layout->setSpacing(2);
        auto *header = new QHBoxLayout; header->setSpacing(0);
        auto *grip = button(tr("Move favourites"), tr("Drag to move favourites"));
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
        auto *close = button(tr("Hide favourites"), tr("Hide favourites; reopen from toolbar"));
        close->setIcon(SkritaVisual::icon(SkritaVisual::Close)); header->addWidget(close); layout->addLayout(header);
        connect(close, &QToolButton::clicked, this, [this] { hide(); ws->saveOverlay(QStringLiteral("favourites")); });
        auto *scroll = new QScrollArea(this); scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setMinimumWidth(48);
        scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        // Explicit pen-accessible scrolling leaves all 48 DIP of tile width intact.
        auto *up = button(tr("Previous brushes"), tr("Scroll favourites up")); up->setIcon(SkritaVisual::icon(SkritaVisual::Up)); layout->addWidget(up);
        connect(up, &QToolButton::clicked, this, [scroll] { scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->value() - 56); });
        scroll->viewport()->setPalette(palette());scroll->viewport()->setBackgroundRole(QPalette::Window);scroll->viewport()->setAutoFillBackground(true);
        auto *content = new QWidget(scroll);SkritaVisual::apply(content);content->setAutoFillBackground(true);
        tiles = new QGridLayout(content); tiles->setContentsMargins(0, 0, 0, 0); tiles->setSpacing(2); tiles->setAlignment(Qt::AlignTop);
        scroll->setWidget(content); layout->addWidget(scroll, 1);
        auto *down = button(tr("More brushes"), tr("Scroll favourites down")); down->setIcon(SkritaVisual::icon(SkritaVisual::Down)); layout->addWidget(down);
        connect(down, &QToolButton::clicked, this, [scroll] { scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->value() + 56); });
        auto *footer = new QHBoxLayout; footer->setSpacing(0);
        auto *add = button(tr("Add brush"), tr("Add an installed brush to favourites")); add->setIcon(SkritaVisual::icon(SkritaVisual::Add)); footer->addWidget(add);
        connect(add, &QToolButton::clicked, this, [this] { openPicker(-1); });
        auto *remove = button(tr("Remove brush"), tr("Remove selected favourite (resource is kept)")); remove->setIcon(SkritaVisual::icon(SkritaVisual::Remove)); footer->addWidget(remove); layout->addLayout(footer);
        connect(remove, &QToolButton::clicked, this, [this] {
            const int index = removalIndex >= 0 ? removalIndex : selectedIndex();
            if (index < 0 || index >= entries.size()) return;
            delete entries[index].tile; entries.removeAt(index);
            for (int i=0;i<entries.size();++i) tiles->addWidget(entries[i].tile,i/2,i%2,Qt::AlignHCenter);
            removalIndex = -1; save(); sync();
        });
        picker = new QWidget(this); SkritaVisual::apply(picker);picker->setAutoFillBackground(true); picker->setWindowFlags(Qt::Widget);
        auto *pickLayout = new QVBoxLayout(picker);
        chooser = new KisPresetChooser(picker); chooser->setIconSize(48);
        chooser->setViewModeToThumbnail(); pickLayout->addWidget(chooser);
        auto *use = button(tr("Use selected brush"), tr("Use selected installed brush")); use->setText(tr("Use selected brush")); pickLayout->addWidget(use);
        auto *cancel = button(tr("Cancel brush picker"), tr("Cancel brush picker")); cancel->setText(tr("Cancel")); pickLayout->addWidget(cancel);
        connect(cancel, &QToolButton::clicked, picker, &QWidget::hide);
        connect(use, &QToolButton::clicked, this, [this] { acceptPicker(); });
        picker->hide();
        status = new QLabel(this); status->setWordWrap(true); status->setAccessibleName(tr("Brush mode")); layout->addWidget(status);
        load();
        auto refresh = [this] { resolve(); sync(); };
        connect(model, &QAbstractItemModel::modelReset, this, refresh);
        connect(model, &QAbstractItemModel::dataChanged, this, refresh);
        connect(model, &QAbstractItemModel::rowsInserted, this, refresh);
        connect(model, &QAbstractItemModel::rowsRemoved, this, refresh);
        connect(vm->canvasResourceProvider(), &KisCanvasResourceProvider::sigPaintOpPresetChanged, this, [this] { sync(); });
        connect(vm->canvasResourceProvider(), &KisCanvasResourceProvider::sigNodeChanged, this, [this] { sync(); });
        connect(vm->canvasResourceProvider(), &KisCanvasResourceProvider::sigEffectiveCompositeOpChanged, this, [this] { sync(); });
        connect(ws, &SkritaWorkspace::cancelInteractions, this, [this] { cancelInteractions(); }, Qt::DirectConnection);
        connect(ws, &SkritaWorkspace::documentContextChanged, this, [this] { cancelInteractions(); sync(); });
        connect(ws, &SkritaWorkspace::workspaceActiveChanged, this, [this] { cancelInteractions(); sync(); });
        qApp->installEventFilter(this);
    }
    ~Palette() override { qApp->removeEventFilter(this); cancelInteractions(); delete picker.data(); }
    void integrationReady() { ready = true; sync(); }
protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (event->type() == QEvent::ApplicationDeactivate || event->type() == QEvent::WindowDeactivate || event->type() == QEvent::ScreenChangeInternal) cancelInteractions();
        if (watched == parentWidget() && event->type() == QEvent::Resize && picker && picker->isVisible()) positionPicker();
        if (picker && picker->isVisible() && event->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            picker->hide(); event->accept(); return true;
        }
        return false;
    }
    void paintEvent(QPaintEvent *) override { QPainter painter(this); SkritaVisual::panel(painter,rect()); }
    void resizeEvent(QResizeEvent *e) override { QWidget::resizeEvent(e); positionPicker(); }
    void hideEvent(QHideEvent *e) override { cancelInteractions(); QWidget::hideEvent(e); }
private:
    ReleaseButton *button(const QString &name, const QString &tip) {
        auto *b = new ReleaseButton(this); b->setIconSize(QSize(22,22)); b->setAccessibleName(name); b->setToolTip(tip); return b;
    }
    bool editable() const { return ready && ws && vm && ws->isActive() && ws->activeDocument() && vm->activeNode() && vm->activeNode()->isEditable(); }
    void cancelInteractions() {
        for (auto *b : findChildren<QToolButton *>()) if (auto *safe = dynamic_cast<ReleaseButton *>(b)) safe->cancel();
        if (picker) for (auto *b : picker->findChildren<QToolButton *>()) if (auto *safe = dynamic_cast<ReleaseButton *>(b)) safe->cancel();
        if (moving) { move(moveStart); moving = false; }
        if (picker) picker->hide();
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
    void append(QJsonObject id) {
        Entry e; e.identity = id;
        e.tile = button(id.value("role").toString().replace('_', ' '), QString());
        e.tile->setFixedSize(48, 48); e.tile->setCheckable(true); e.tile->setIconSize(QSize(40, 40));
        auto *tile = e.tile; const int index = entries.size(); entries.append(e); tiles->addWidget(tile, index/2, index%2, Qt::AlignHCenter);
        connect(tile, &QToolButton::clicked, this, [this, tile] {
            for (int i = 0; i < entries.size(); ++i) if (entries[i].tile == tile) {
                if (!editable()) { sync(); return; }
                removalIndex = i;
                if (!entries[i].preset) { openPicker(i); sync(); return; }
                vm->paintOpBox()->resourceSelected(entries[i].preset);
                // Native preset settings remain authoritative after initial role setup.
                QSettings settings;
                const QString key = QStringLiteral("skrita/brushes/initialized/") + entries[i].identity.value("role").toString();
                if (!entries[i].identity.value("replacement").toBool() && !settings.value(key, false).toBool()) {
                    vm->canvasResourceProvider()->setSize(entries[i].identity.value("initial_size_px").toDouble());
                    settings.setValue(key, true);
                }
                sync(); return;
            }
        });
    }
    void resolve() {
        for (auto &e : entries) {
            e.preset = lookup(e.identity);
            QString label = e.identity.value("role").toString().replace('_', ' ');
            if (label.isEmpty()) label = e.identity.value("resource_name").toString();
            e.tile->setAccessibleName(label);
            e.tile->setIcon(e.preset ? QIcon(QPixmap::fromImage(e.preset->thumbnail())) : QIcon());
            e.tile->setToolTip(e.preset ? QStringLiteral("%1\n%2").arg(label, e.preset->name()) : tr("%1 — unavailable; choose replacement").arg(label));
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
        status->setText(vm && vm->canvasResourceProvider()->eraserMode() ? tr("Erase") : QString());
        status->setToolTip(tr("Temporary eraser mode (E)"));
        status->setVisible(!status->text().isEmpty());
        const int selected = selectedIndex();
        for (int i = 0; i < entries.size(); ++i) {
            entries[i].tile->setEnabled(editable());
            entries[i].tile->setChecked(i == selected);
            entries[i].tile->setText(entries[i].preset ? QString() : QStringLiteral("?"));
        }
    }
    void openPicker(int index) {
        if (!editable() || !picker) return;
        replacement = index; positionPicker(); picker->show(); picker->raise(); chooser->setFocus();
    }
    void positionPicker() {
        if (!picker) return;
        // A child of the overlay parent, never a popup/tool window.
        if (picker->parentWidget() == this) picker->setParent(parentWidget(), Qt::Widget);
        const QSize size(qMin(380, parentWidget()->width()), qMin(480, parentWidget()->height()));
        picker->resize(size);
        picker->move(qBound(0, x() + width() + 8, qMax(0, parentWidget()->width() - size.width())),
                     qBound(0, y(), qMax(0, parentWidget()->height() - size.height())));
    }
    void acceptPicker() {
        if (!picker) return;
        if (!editable()) { picker->hide(); return; }
        auto p = chooser->currentResource().dynamicCast<KisPaintOpPreset>();
        if (!p || !p->valid()) return;
        // Re-resolve against the active model: disabled resources cannot be added.
        auto id = identity(p); p = lookup(id); if (!p) return;
        if (replacement >= 0 && replacement < entries.size()) {
            id.insert("role", entries[replacement].identity.value("role"));
            entries[replacement].identity = id;
        } else append(id);
        save(); resolve(); picker->hide(); sync();
    }
    QPointer<SkritaWorkspace> ws;
    QPointer<KisViewManager> vm;
    KisResourceModel *model;
    QGridLayout *tiles = nullptr;
    // positionPicker reparents this as a sibling; it may die before this palette.
    QPointer<QWidget> picker;
    KisPresetChooser *chooser = nullptr;
    QLabel *status = nullptr;
    QString defaultRole;
    qreal initialOpacity = 1.0;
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
    auto *toggle = new QAction(QObject::tr("Favourites"), palette);
    toggle->setObjectName(QStringLiteral("skrita_toggle_favourites"));
    toggle->setToolTip(QObject::tr("Show or hide favourite brushes"));
    if (!workspace->registerOverlay(QStringLiteral("favourites"), palette, QRect(8, 64, 108, 408), toggle)) {
        delete palette; return nullptr;
    }
    palette->integrationReady();
    return palette;
}
