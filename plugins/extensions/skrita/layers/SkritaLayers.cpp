// SPDX-License-Identifier: GPL-2.0-or-later
#include "SkritaLayers.h"
#include "../brushes/PaletteStyle.h"
#include "../SkritaWorkspace.h"
#include <KisViewManager.h>
#include <KisDocument.h>
#include <kis_shape_controller.h>
#include <KisSelectionActionsAdapter.h>
#include <kis_node_model.h>
#include <kis_node_manager.h>
#include <kis_node.h>
#include <kis_image.h>
#include <kis_group_layer.h>
#include <kis_cmb_composite.h>
#include <KoCompositeOp.h>
#include <KoCompositeOpRegistry.h>
#include <KoColorSpace.h>
#include <QCheckBox>
#include <QSlider>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QStackedWidget>
#include <QScrollArea>
#include <QScrollBar>
#include <kis_layer_properties_icons.h>
#include <kactioncollection.h>
#include <QAction>
#include <QApplication>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QKeyEvent>
#include <QDrag>
#include <QMouseEvent>
#include <QPushButton>
#include <QToolButton>
#include <QMenu>
#include <QTimer>
#include <QHBoxLayout>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QTreeView>
#include <QVBoxLayout>
#include <QSignalBlocker>
#include <memory>

namespace {
// Absolute positioning makes a single pen tap useful anywhere on the track.
// Commit once on release; keyboard/wheel changes use the same native command.
class OpacitySlider : public QSlider {
public:
    explicit OpacitySlider(QWidget *parent) : QSlider(Qt::Horizontal, parent) {}
protected:
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton) { e->ignore(); return; }
        setFocus(); setSliderDown(true); position(e); e->accept();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (isSliderDown()) { position(e); e->accept(); }
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton && isSliderDown()) {
            position(e); setSliderDown(false); e->accept();
        }
    }
private:
    void position(QMouseEvent *e) {
        QStyleOptionSlider opt; initStyleOption(&opt);
        const QRect groove = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderGroove, this);
        const QRect handle = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, this);
        setValue(QStyle::sliderValueFromPosition(minimum(), maximum(),
            e->pos().x() - groove.left() - handle.width()/2,
            qMax(1, groove.width() - handle.width()), opt.upsideDown));
    }
};
class LayerCheckBox : public QCheckBox {
public:
    using QCheckBox::QCheckBox;
protected:
    bool hitButton(const QPoint &point) const override { return rect().contains(point); }
};
class LayerTree : public QTreeView {
public:
    using QTreeView::QTreeView;
    bool dragging = false;
    void cancelDrag() { if (dragging) QDrag::cancel(); }
protected:
    void startDrag(Qt::DropActions actions) override {
        dragging = true;
        QTreeView::startDrag(actions);
        dragging = false;
    }
};
class Rows : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem &o, const QModelIndex &i) const override {
        QSize s = QStyledItemDelegate::sizeHint(o, i); s.setHeight(64); return s;
    }
protected:
    void initStyleOption(QStyleOptionViewItem *o, const QModelIndex &i) const override {
        QStyledItemDelegate::initStyleOption(o, i);
        const QImage thumb = qvariant_cast<QImage>(i.data(KisNodeModel::BeginThumbnailRole + 48));
        if(!thumb.isNull()) {
            QImage preview(48,48,QImage::Format_ARGB32_Premultiplied);preview.fill(QColor("#f6f7f6"));
            QPainter painter(&preview);
            for(int y=0;y<48;y+=8)for(int x=0;x<48;x+=8)if((x/8+y/8)%2)painter.fillRect(QRect(x,y,8,8),QColor("#dfe2e2"));
            const QImage scaled=thumb.scaled(48,48,Qt::KeepAspectRatio,Qt::SmoothTransformation);
            painter.drawImage(QPoint((48-scaled.width())/2,(48-scaled.height())/2),scaled);painter.end();
            o->icon=QIcon(QPixmap::fromImage(preview));o->features|=QStyleOptionViewItem::HasDecoration;
        }
        o->decorationSize = QSize(48,48);
        if (i.data(KisNodeModel::ShouldGrayOutRole).toBool()) o->text += QStringLiteral(" (hidden)");
    }
};
class Palette : public QFrame {
public:
    Palette(SkritaWorkspace *w, KisViewManager *v) : QFrame(w->overlayParent()), workspace(w), view(v) {
        SkritaVisual::apply(this); setStyleSheet(styleSheet()+QStringLiteral("QToolButton:disabled,QPushButton:disabled {color:#979b9d;} QSpinBox:disabled {color:#979b9d;background:#e4e5e4;}")); setFrameShape(QFrame::NoFrame); setAutoFillBackground(true);
        setAccessibleName(tr("Layers"));
        auto layout = new QVBoxLayout(this); layout->setContentsMargins(6,3,6,6); layout->setSpacing(3);
        auto top = new QHBoxLayout;
        grip = new QLabel(tr("Layers"), this); grip->setToolTip(tr("Drag to move layers")); grip->setFocusPolicy(Qt::StrongFocus); grip->setMinimumHeight(44); grip->installEventFilter(this);
        top->addWidget(grip); auto close = new QToolButton(this);close->setIcon(SkritaVisual::icon(SkritaVisual::Close)); close->setFixedSize(44,44);
        close->setAccessibleName(tr("Hide layers")); top->addWidget(close); layout->addLayout(top);
        connect(close, &QToolButton::clicked, this, [this]{ hide(); workspace->saveOverlay(QStringLiteral("layers")); });
        tree = new LayerTree(this); tree->setHeaderHidden(true); tree->setItemDelegate(new Rows(tree));
        tree->setSelectionMode(QAbstractItemView::SingleSelection); tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
        // Native model validates hierarchy and routes drops through undoable node insertion.
        tree->setDragDropMode(QAbstractItemView::InternalMove); tree->setDefaultDropAction(Qt::MoveAction);
        tree->setAccessibleName(tr("Document layers")); tree->setIndentation(16);tree->setUniformRowHeights(true);
        tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        tree->setIconSize(QSize(48,48));
        opacity = new QSpinBox(this); opacity->setRange(0,100); opacity->setSuffix(tr(" %")); opacity->setMinimumHeight(44);
        opacity->setObjectName(QStringLiteral("skrita_layer_opacity_percent"));
        opacity->setAccessibleName(tr("Layer opacity percent")); opacity->setKeyboardTracking(false);
        opacitySlider = new OpacitySlider(this); opacitySlider->setRange(0,100); opacitySlider->setMinimumSize(48,44);
        opacitySlider->setObjectName(QStringLiteral("skrita_layer_opacity_slider"));
        opacitySlider->setAccessibleName(tr("Layer opacity")); opacitySlider->setToolTip(tr("Layer opacity")); opacitySlider->installEventFilter(this);
        opacitySlider->setStyleSheet(QStringLiteral("QSlider::groove:horizontal {height:6px;background:#c5c9ca;border-radius:3px;} QSlider::handle:horizontal {width:24px;margin:-12px 0;background:#f7f7f6;border:1px solid #7894a7;border-radius:12px;} QSlider::sub-page:horizontal {background:#8da5b6;border-radius:3px;}"));
        auto *opacityRow = new QHBoxLayout; opacityRow->setSpacing(3);
        opacityRow->addWidget(opacitySlider,1); opacityRow->addWidget(opacity);
        connect(opacity,QOverload<int>::of(&QSpinBox::valueChanged),this,[this]{opacityDirty=true;});
        connect(opacity, &QSpinBox::editingFinished, this, [this]{
            if(opacityDirty) { opacityDirty=false; commitOpacity(opacity->value()); }
        });
        connect(opacitySlider, &QSlider::valueChanged, this, [this](int value){
            QSignalBlocker block(opacity); opacity->setValue(value);
            if (!opacitySlider->isSliderDown()) commitOpacity(value);
        });
        connect(opacitySlider, &QSlider::sliderPressed, this, [this]{
            opacityDragNode = valid() ? view->nodeManager()->activeNode() : KisNodeSP();
        });
        connect(opacitySlider, &QSlider::sliderReleased, this, [this]{
            if (!cancelling && valid() && opacityDragNode == view->nodeManager()->activeNode())
                commitOpacity(opacitySlider->value());
            opacityDragNode.clear();
        });
        auto *buttons = new QHBoxLayout; buttons->setSpacing(0); layout->addLayout(buttons);
        auto button = [this,buttons](const QString &label, SkritaVisual::Symbol symbol, auto fn) {
            auto *b = new QToolButton(this);b->setIcon(SkritaVisual::icon(symbol));b->setIconSize(QSize(22,22));b->setFixedSize(44,44);
            b->setToolTip(label);b->setAccessibleName(label);b->setFocusPolicy(Qt::StrongFocus);
            buttons->addWidget(b);connect(b,&QToolButton::clicked,this,fn);return b;
        };
        bindNative(button(tr("Add layer"), SkritaVisual::Add, [this]{ native("add_new_paint_layer"); }), "add_new_paint_layer");
        bindNative(button(tr("Delete layer"), SkritaVisual::Remove, [this]{ native("remove_layer"); }), "remove_layer");
        bindNative(button(tr("Duplicate layer"), SkritaVisual::Duplicate, [this]{ native("duplicatelayer"); }), "duplicatelayer");
        auto *more=button(tr("Layer actions"), SkritaVisual::More, []{});
        auto *menu=new QMenu(more);SkritaVisual::apply(menu);menu->setStyleSheet(menu->styleSheet()+QStringLiteral("QMenu {background:#f1f1f0;color:#45484a;border:1px solid #b4b7b7;} QMenu::item {min-height:44px;padding:0 16px;} QMenu::item:selected {background:#d3e3ed;}"));
        raiseAction = menu->addAction(SkritaVisual::icon(SkritaVisual::Up),tr("Raise layer"),this,[this]{ if(raiseAction->isEnabled() && valid()) view->nodeManager()->raiseNode(); });
        lowerAction = menu->addAction(SkritaVisual::icon(SkritaVisual::Down),tr("Lower layer"),this,[this]{ if(lowerAction->isEnabled() && valid()) view->nodeManager()->lowerNode(); });
        renameAction = menu->addAction(SkritaVisual::icon(SkritaVisual::Rename),tr("Rename layer"),this,[this]{
            if(valid() && renameAction->isEnabled()) { pages->setCurrentIndex(0); tree->setFocus(); tree->edit(tree->currentIndex()); }
        });
        visibilityAction = menu->addAction(SkritaVisual::icon(SkritaVisual::Eye),tr("Toggle visibility"),this,[this]{ toggleProperty(KisLayerPropertiesIcons::visible); });
        menu->addAction(tr("Advanced layer controls"),this,[this]{ sync(); pages->setCurrentIndex(1); });
        connect(menu,&QMenu::aboutToShow,this,[this]{sync();});
        more->setMenu(menu);more->setPopupMode(QToolButton::InstantPopup);
        layout->addWidget(new QLabel(tr("Opacity"),this)); layout->addLayout(opacityRow);
        pages = new QStackedWidget(this); pages->setObjectName(QStringLiteral("skrita_layer_pages"));
        pages->addWidget(tree); layout->addWidget(pages,1);
        auto *advanced = new QWidget(pages);
        auto *advancedLayout = new QVBoxLayout(advanced); advancedLayout->setContentsMargins(0,0,0,0); advancedLayout->setSpacing(3);
        auto *back = new QPushButton(tr("Back to layers"), advanced); back->setMinimumHeight(44);
        connect(back,&QPushButton::clicked,this,[this]{pages->setCurrentIndex(0);}); advancedLayout->addWidget(back);
        auto *scroll = new QScrollArea(advanced); scroll->setWidgetResizable(true); scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->verticalScrollBar()->setStyleSheet(QStringLiteral("QScrollBar:vertical {background:#e5e6e5;width:20px;margin:0;} QScrollBar::handle:vertical {background:#b6bdbf;min-height:44px;border-radius:3px;} QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical {height:0;} QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical {background:transparent;}"));
        advancedLayout->addWidget(scroll,1);
        auto *controls = new QWidget(scroll); SkritaVisual::apply(controls); controls->setStyleSheet(controls->styleSheet()+QStringLiteral("QPushButton:disabled,QCheckBox:disabled {color:#979b9d;}")); controls->setAutoFillBackground(true); scroll->viewport()->setPalette(palette()); auto *form = new QVBoxLayout(controls); form->setContentsMargins(0,0,0,0); form->setSpacing(3);
        blend = new KisCompositeOpComboBox(controls); blend->setMinimumHeight(44); blend->setMinimumWidth(0);
        blend->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon); blend->setMinimumContentsLength(1);
        blend->setStyleSheet(QStringLiteral("QComboBox {color:#45484a;background:#f7f7f6;border:1px solid #b8bbbb;border-radius:3px;padding:3px;} QComboBox:disabled {color:#979b9d;background:#e4e5e4;}"));
        SkritaVisual::apply(blend->view());
        blend->setObjectName(QStringLiteral("skrita_layer_blend_mode")); blend->setAccessibleName(tr("Layer blend mode"));
        form->addWidget(new QLabel(tr("Blend mode"),controls)); form->addWidget(blend);
        connect(blend,QOverload<int>::of(&QComboBox::activated),this,[this](int){
            if (!valid() || !blend->isEnabled()) return;
            auto node = view->nodeManager()->activeNode();
            const auto *current = node ? node->compositeOp() : nullptr;
            const QString id = blend->selectedCompositeOp().id();
            if (current && current->colorSpace()->hasCompositeOp(id))
                view->nodeManager()->setNodeCompositeOp(node,current->colorSpace()->compositeOp(id));
        });

        const QList<KoID> ids {KisLayerPropertiesIcons::visible, KisLayerPropertiesIcons::locked,
                              KisLayerPropertiesIcons::inheritAlpha, KisLayerPropertiesIcons::alphaLocked};
        const QStringList labels {tr("Visible"),tr("Locked"),tr("Inherit alpha"),tr("Lock alpha")};
        for (int i=0; i<ids.size(); ++i) {
            auto *check = new LayerCheckBox(labels[i],controls); check->setMinimumHeight(44); check->setAccessibleName(labels[i]);
            check->setToolTip(i==2 ? tr("Use the transparency of lower layers in this group (native alpha inheritance).") : labels[i]);
            form->addWidget(check); propertyControls.append(qMakePair(ids[i],check));
            connect(check,&QCheckBox::clicked,this,[this,id=ids[i]]{toggleProperty(id);});
        }
        auto addActionButton = [this,form,controls](const QString &label,const char *id) {
            auto *b = new QPushButton(label,controls); b->setMinimumHeight(44); b->setAccessibleName(label);
            b->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed); form->addWidget(b);
            bindNative(b,id); connect(b,&QPushButton::clicked,this,[this,id]{native(id);}); return b;
        };
        addActionButton(tr("New group"),"add_new_group_layer");
        addActionButton(tr("Group selected layer"),"create_quick_group");
        addActionButton(tr("Ungroup"),"quick_ungroup");
        mergeButton = addActionButton(tr("Merge with layer below"),"merge_layer");
        mergeButton->setToolTip(tr("Merge the selected layer or group using Krita's undoable merge command. This rasterizes a group when Merge Group is shown."));
        addActionButton(tr("Duplicate layer"),"duplicatelayer");
        addActionButton(tr("Delete layer"),"remove_layer");
        form->addStretch(); scroll->setWidget(controls); pages->addWidget(advanced);
        connect(w,&SkritaWorkspace::documentContextChanged,this,[this]{
            cancel();
            // View/document signals can precede initialization of the native canvas.
            // Bind after the current view transition has completed.
            QTimer::singleShot(0,this,[this]{bind();});
        });
        connect(w,&SkritaWorkspace::cancelInteractions,this,[this]{ cancel(); },Qt::DirectConnection);
        connect(w,&SkritaWorkspace::workspaceActiveChanged,this,[this](bool active){ if(active) QTimer::singleShot(0,this,[this]{bind();}); });
        connect(view->nodeManager(),&KisNodeManager::sigUiNeedChangeActiveNode,this,[this](KisNodeSP){ sync(); });
        bind();
    }
    ~Palette() override {
        tree->cancelDrag();
        tree->setModel(nullptr);
        delete model;
        model=nullptr;
        adapter.reset();
    }
    bool valid() const { return workspace && view && document && document == workspace->activeDocument() && view->document() == document; }
    bool nativeEnabled(QAction *action, KisNodeSP node) const {
        if(!valid() || !model || !action || !action->isEnabled()) return false;
        const QString id = action->objectName();
        if(id == QStringLiteral("merge_layer")) {
            if(!node || !node->isEditable(false) || !node->inherits("KisLayer")) return false;
            auto below = node->prevSibling();
            return node->inherits("KisGroupLayer") || (below && below->inherits("KisLayer") && below->isEditable(false));
        }
        if(id == QStringLiteral("quick_ungroup"))
            return node && node->isEditable(false) && (node->inherits("KisGroupLayer") || (node->parent() && node->parent()->parent()));
        if(id == QStringLiteral("create_quick_group"))
            return node && node->isEditable(false) && node->inherits("KisLayer");
        return true;
    }
    void native(const char *id) {
        if(!valid()) return;
        auto node = view->nodeManager()->activeNode();
        auto *action = view->actionCollection()->action(QString::fromLatin1(id));
        if(!nativeEnabled(action,node)) return;
        // This compact editor has single selection. Never apply a structural
        // action to an unrelated multi-selection left by another native view.
        if(node) view->nodeManager()->slotSetSelectedNodes(KisNodeList{node});
        action->trigger();
    }
    void cancelOpacityDrag() {
        cancelling = true;
        opacitySlider->setSliderDown(false);
        opacityDragNode.clear();
        if (QWidget::mouseGrabber() == opacitySlider) opacitySlider->releaseMouse();
        cancelling = false;
    }
    void cancel() {
        cancelOpacityDrag();
        if(moving) move(origin);
        moving=false;
        if(QWidget::mouseGrabber()==grip) grip->releaseMouse();
        if(auto focus=QApplication::focusWidget()) {
            if(isAncestorOf(focus) && focus != grip) {
                QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                QApplication::sendEvent(focus,&escape);
            }
        }
        for(auto *menu:findChildren<QMenu*>())menu->close();
        tree->cancelDrag();
        sync();
    }
    void bind() {
        cancel();
        tree->setModel(nullptr); delete model; model=nullptr; adapter.reset();
        document=workspace->activeDocument();
        bool ok=document && view && view->document()==document; tree->setEnabled(ok); opacity->setEnabled(ok);
        if(!ok) { sync(); return; }
        auto shape=dynamic_cast<KisShapeController*>(document->shapeController()); if(!shape) { sync(); return; }
        adapter.reset(new KisSelectionActionsAdapter(view->selectionManager()));
        model=new KisNodeModel(this); model->setDummiesFacade(shape,view->image(),shape,adapter.get(),view->nodeManager());
        model->setIdleTaskManager(view->idleTasksManager()); tree->setModel(model);
        connect(tree->selectionModel(),&QItemSelectionModel::currentChanged,this,[this](const QModelIndex &i){
            if(!valid() || !model || !i.isValid()) return;
            auto node=model->nodeFromIndex(i); if(!node) return;
            view->nodeManager()->slotSetSelectedNodes(KisNodeList{node});
            model->setData(i,true,KisNodeModel::ActiveRole); sync();
        });
        connect(model,&QAbstractItemModel::dataChanged,this,[this]{ sync(); });
        connect(model,&QAbstractItemModel::modelReset,this,[this]{ sync(); });
        tree->expandAll(); sync();
    }
    void bindNative(QAbstractButton *button, const char *id) {
        auto *action = view->actionCollection()->action(QString::fromLatin1(id));
        nativeButtons.append(qMakePair(button,action));
        if(action) connect(action,&QAction::changed,this,[this]{sync();});
    }
    bool opacitySupported(KisNodeSP node) const {
        return node && node->isEditable(false) && (node->inherits("KisLayer") || node->inherits("KisColorizeMask"));
    }
    void commitOpacity(int value) {
        if(!valid()) return;
        auto node = view->nodeManager()->activeNode();
        if(opacitySupported(node)) view->nodeManager()->setNodeOpacity(node,qRound(value*255.0/100));
    }
    void toggleProperty(const KoID &id) {
        if(!valid()) return;
        auto node = view->nodeManager()->activeNode(); if(!node) return;
        if(id != KisLayerPropertiesIcons::visible && id != KisLayerPropertiesIcons::locked && !node->isEditable(false)) return;
        auto props = node->sectionModelProperties();
        for(auto &p:props) if(p.id == id.id()) {
            p.state = !p.state.toBool(); view->nodeManager()->trySetNodeProperties(node,view->image(),props); break;
        }
        sync();
    }
    void sync() {
        const bool context = valid() && model;
        auto node = context ? view->nodeManager()->activeNode() : KisNodeSP();
        if(watchedOpacityNode != node.data()) {
            disconnect(opacityConnection); watchedOpacityNode = node.data();
            if(node) opacityConnection = connect(node.data(),&KisNode::opacityChanged,this,[this]{sync();});
        }
        if (opacitySlider->isSliderDown() && node != opacityDragNode) cancelOpacityDrag();
        const bool editable = node && node->isEditable(false);
        opacity->setEnabled(opacitySupported(node)); opacitySlider->setEnabled(opacitySupported(node));
        blend->setEnabled(false);
        for(const auto &binding:nativeButtons) binding.first->setEnabled(context && nativeEnabled(binding.second,node));
        renameAction->setEnabled(editable);
        visibilityAction->setEnabled(bool(node));
        raiseAction->setEnabled(editable && (node->nextSibling() || (node->parent() && node->parent() != view->image()->root())));
        lowerAction->setEnabled(editable && (node->prevSibling() || (node->parent() && node->parent() != view->image()->root())));
        for(const auto &binding:propertyControls) {
            QSignalBlocker block(binding.second); binding.second->setChecked(false); binding.second->setEnabled(false);
            if(!node) continue;
            for(const auto &p:node->sectionModelProperties()) if(p.id == binding.first.id()) {
                binding.second->setChecked(p.state.toBool());
                binding.second->setEnabled(editable || binding.first == KisLayerPropertiesIcons::visible || binding.first == KisLayerPropertiesIcons::locked);
            }
        }
        if(!node) return;
        QSignalBlocker block(tree->selectionModel()); tree->setCurrentIndex(model->indexFromNode(node));
        if(!opacitySlider->isSliderDown()) {
            const int percent = qRound(node->opacity()*100.0/255);
            QSignalBlocker spin(opacity), slider(opacitySlider); opacity->setValue(percent); opacitySlider->setValue(percent); opacityDirty=false;
        }
        const auto *op = node->compositeOp();
        auto *group = dynamic_cast<KisGroupLayer*>(node.data());
        if(opacitySupported(node) && op) {
            QSignalBlocker blockBlend(blend); blend->validate(op->colorSpace());
            blend->selectCompositeOp(KoCompositeOpRegistry::instance().getKoID(op->id()));
            blend->setEnabled(!group || !group->passThroughMode());
        }
        // Match the native command's meaning, especially when a group is selected.
        mergeButton->setText(group ? tr("Merge group") : tr("Merge with layer below"));
        mergeButton->setAccessibleName(mergeButton->text());
    }

protected:
    void paintEvent(QPaintEvent *) override { QPainter p(this);SkritaVisual::panel(p,rect()); }
    bool eventFilter(QObject *o,QEvent *e) override {
        if(o == opacitySlider) {
            if(e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
                cancelOpacityDrag(); sync(); return true;
            }
            if(e->type() == QEvent::UngrabMouse && opacitySlider->isSliderDown()) {
                cancelOpacityDrag(); sync();
            }
        }
        if(o==grip) {
            if(e->type()==QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key()==Qt::Key_Escape) {
                cancel(); return true;
            }
            if(e->type()==QEvent::MouseButtonPress) {
                auto m=static_cast<QMouseEvent*>(e); if(m->button()!=Qt::LeftButton) return true;
                grip->setFocus(); moving=true; origin=pos(); start=m->globalPos(); grip->grabMouse();
                if(QWidget::mouseGrabber()!=grip) moving=false;
                return true;
            }
            if(e->type()==QEvent::MouseMove && moving) {
                QPoint p=origin+static_cast<QMouseEvent*>(e)->globalPos()-start;
                p.setX(qBound(0,p.x(),qMax(0,parentWidget()->width()-width())));
                p.setY(qBound(0,p.y(),qMax(0,parentWidget()->height()-height()))); move(p); return true;
            }
            if(e->type()==QEvent::MouseButtonRelease) {
                if(moving) { moving=false; grip->releaseMouse(); workspace->saveOverlay(QStringLiteral("layers")); } return true;
            }
            if(e->type()==QEvent::UngrabMouse) moving=false;
        }
        return QFrame::eventFilter(o,e);
    }
private:
    QPointer<SkritaWorkspace> workspace; QPointer<KisViewManager> view; QPointer<KisDocument> document;
    KisNodeModel *model=nullptr; std::unique_ptr<KisSelectionActionsAdapter> adapter;
    QPointer<KisNode> watchedOpacityNode; QMetaObject::Connection opacityConnection;
    KisNodeSP opacityDragNode; // Cleared on release, cancellation or document/selection changes.
    LayerTree *tree; QSpinBox *opacity; OpacitySlider *opacitySlider;
    KisCompositeOpComboBox *blend; QStackedWidget *pages; QPushButton *mergeButton;
    QAction *raiseAction, *lowerAction, *renameAction, *visibilityAction;
    QList<QPair<QAbstractButton*,QAction*>> nativeButtons;
    QList<QPair<KoID,QCheckBox*>> propertyControls;
    QLabel *grip; bool moving=false, cancelling=false, opacityDirty=false; QPoint start,origin;
};
}
QWidget *createSkritaLayers(SkritaWorkspace *workspace, KisViewManager *view) {
    if(!workspace || !view || !workspace->overlayParent()) return nullptr;
    auto palette=new Palette(workspace,view); auto toggle=new QAction(QObject::tr("Layers"),palette);
    toggle->setObjectName(QStringLiteral("skrita_toggle_layers"));
    const int width=workspace->overlayParent()->width();
    if(!workspace->registerOverlay(QStringLiteral("layers"),palette,QRect(qMax(0,width-248),qMax(72,workspace->overlayParent()->height()/3),232,540),toggle)) { delete palette; return nullptr; }
    return palette;
}
