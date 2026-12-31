// SPDX-License-Identifier: GPL-2.0-or-later
#include "SkritaLayers.h"
#include "LayerExtras.h"
#include "../brushes/PaletteStyle.h"
#include "../SkritaWorkspace.h"
#include <KisViewManager.h>
#include <KisDocument.h>
#include <kis_shape_controller.h>
#include <KisSelectionActionsAdapter.h>
#include <kis_node_model.h>
#include <kis_node_manager.h>
#include <kis_node_commands_adapter.h>
#include <kis_node_view_color_scheme.h>
#include <kundo2command.h>
#include <kundo2magicstring.h>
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
#include <QStyleOptionSpinBox>
#include <QWidgetAction>
#include <QHelpEvent>
#include <QToolTip>
#include <QCache>
#include <functional>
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
// Paint the arrows ourselves: inherited platform themes may supply invisible
// image assets for QSpinBox even though its hit areas remain active.
class OpacitySpinBox : public QSpinBox {
public:
    using QSpinBox::QSpinBox;
protected:
    void stepBy(int steps) override {
        QSpinBox::stepBy(steps);
        Q_EMIT editingFinished();
    }
    void paintEvent(QPaintEvent *event) override {
        QSpinBox::paintEvent(event);
        QStyleOptionSpinBox option; initStyleOption(&option);
        QPainter painter(this); painter.setRenderHint(QPainter::Antialiasing);
        for (auto control : {QStyle::SC_SpinBoxUp, QStyle::SC_SpinBoxDown}) {
            const QRect r = style()->subControlRect(QStyle::CC_SpinBox, &option, control, this);
            painter.fillRect(r.adjusted(1,1,-1,-1), isEnabled() ? QColor("#ededec") : QColor("#e4e5e4"));
            SkritaVisual::draw(painter, control == QStyle::SC_SpinBoxUp ? SkritaVisual::Up : SkritaVisual::Down,
                              QRectF(r.center().x()-9,r.center().y()-9,18,18),
                              isEnabled() ? QColor("#45484a") : QColor("#979b9d"));
        }
    }
};
QIcon trashIcon() {
    QPixmap pixmap(48,48); pixmap.setDevicePixelRatio(2); pixmap.fill(Qt::transparent);
    QPainter p(&pixmap); p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor("#585b5d"),1.6));
    p.drawLine(4,6,20,6); p.drawRect(QRectF(7,6,10,14));
    p.drawRect(QRectF(9,3,6,3)); p.drawLine(10,9,10,17); p.drawLine(14,9,14,17);p.end();
    return QIcon(pixmap);
}
// Labels are native metadata. Keep their edits on the same document undo stack
// as opacity, without repainting or replacing the image's native layer graph.
class ColorLabelCommand : public KUndo2Command {
public:
    ColorLabelCommand(KisNodeSP node, int label)
        : KUndo2Command(kundo2_i18n("Set Layer Color Label")), node(node), before(node->colorLabelIndex()), after(label) {}
    void redo() override { node->setColorLabelIndex(after); }
    void undo() override { node->setColorLabelIndex(before); }
private:
    KisNodeSP node; int before, after;
};
class Rows : public QStyledItemDelegate {
public:
    explicit Rows(QObject *parent) : QStyledItemDelegate(parent), previews(256) {}
    std::function<void(const QModelIndex &, int, QPoint)> activateControl;
    static QRect controlRect(const QRect &row, int control) {
        // Controls fit the compact palette at 200px, including group indentation.
        return QRect(row.right()-5*30+1+control*30,row.bottom()-31,30,32);
    }
    static QList<KoID> properties() {
        return {KisLayerPropertiesIcons::visible, KisLayerPropertiesIcons::locked,
                KisLayerPropertiesIcons::inheritAlpha, KisLayerPropertiesIcons::alphaLocked};
    }
    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return QSize(160,84); }
    void paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &i) const override {
        QStyleOptionViewItem base(o); initStyleOption(&base,i);
        base.text.clear(); base.icon=QIcon(); base.features &= ~QStyleOptionViewItem::HasDecoration;
        const QWidget *widget=o.widget;
        (widget ? widget->style() : QApplication::style())->drawControl(QStyle::CE_ItemViewItem,&base,p,widget);
        // This role must match setPreferredThumnalSize(48) below; other sizes
        // force synchronous createPreferredThumbnail calls on the GUI thread.
        const QImage thumb=qvariant_cast<QImage>(i.data(KisNodeModel::BeginThumbnailRole+48));
        const QRect thumbnail(o.rect.left()+3,o.rect.top()+3,44,44);
        p->save();p->setClipRect(o.rect);
        if(!thumb.isNull()) {
            const qint64 key=thumb.cacheKey();
            QPixmap *preview=previews.object(key);
            if(!preview) {
                QImage image(44,44,QImage::Format_ARGB32_Premultiplied);image.fill(QColor("#f6f7f6"));
                QPainter checker(&image);
                for(int y=0;y<44;y+=8)for(int x=0;x<44;x+=8)
                    if((x/8+y/8)%2)checker.fillRect(x,y,8,8,QColor("#dfe2e2"));
                const QImage scaled=thumb.scaled(44,44,Qt::KeepAspectRatio,Qt::SmoothTransformation);
                checker.drawImage(QPoint((44-scaled.width())/2,(44-scaled.height())/2),scaled);checker.end();
                preview=new QPixmap(QPixmap::fromImage(image));previews.insert(key,preview);
            }
            p->drawPixmap(thumbnail.topLeft(),*preview);
        } else {
            base.icon=i.data(Qt::DecorationRole).value<QIcon>();base.icon.paint(p,thumbnail);
        }
        p->setPen(QColor("#45484a"));p->setFont(base.font);
        QRect name(o.rect.left()+52,o.rect.top()+3,qMax(0,o.rect.width()-55),24);
        p->drawText(name,Qt::AlignVCenter,base.fontMetrics.elidedText(i.data().toString(),Qt::ElideRight,name.width()));
        if(i.data(KisNodeModel::ShouldGrayOutRole).toBool()) {
            p->setPen(QColor("#777c7e"));p->drawText(name.translated(0,21),Qt::AlignVCenter,tr("Hidden"));
        }
        const auto *model=static_cast<const KisNodeModel*>(i.model());
        const auto node=model->nodeFromIndex(i);
        const auto props=node ? node->sectionModelProperties() : KisBaseNode::PropertyList();
        const auto ids=properties();
        for(int c=0;c<5;++c) {
            const QRect r=controlRect(o.rect,c).adjusted(1,1,-1,-1);
            bool available=c==4 && bool(node), checked=false;
            if(c<4)for(const auto &prop:props)if(prop.id==ids[c].id()) {
                available=c<2 || node->isEditable(false);checked=prop.state.toBool();break;
            }
            p->setPen(QPen(checked?QColor("#7894a7"):QColor("#c5c9ca"),1));
            p->setBrush(checked?QColor("#d3e3ed"):QColor("#f1f1f0"));p->drawRect(r);
            const QColor ink=available?QColor("#45484a"):QColor("#adb1b2");
            if(c==0) {
                SkritaVisual::draw(*p,SkritaVisual::Eye,r.adjusted(3,3,-3,-3),ink);
                if(!checked) {p->setPen(QPen(ink,1.5));p->drawLine(r.topLeft()+QPoint(5,5),r.bottomRight()-QPoint(5,5));}
            } else if(c==1) {
                p->setPen(QPen(ink,1.5));p->setBrush(Qt::NoBrush);
                QRect lock(r.center().x()-6,r.center().y()-1,12,10);p->drawRect(lock);
                p->drawArc(QRect(lock.left()+2,lock.top()-8,8,12),0,checked?180*16:140*16);
            } else if(c<4) {
                p->setPen(ink);p->drawText(r.adjusted(0,-4,0,-4),Qt::AlignCenter,QString::fromUtf8("α"));
                if(c==2) {p->drawLine(r.left()+7,r.bottom()-5,r.right()-7,r.bottom()-5);p->drawLine(r.right()-10,r.bottom()-8,r.right()-7,r.bottom()-5);}
                else {p->setBrush(Qt::NoBrush);p->drawRect(r.right()-10,r.bottom()-11,7,7);p->drawArc(QRect(r.right()-9,r.bottom()-15,5,7),0,180*16);}
            } else {
                p->setPen(QPen(ink,1));p->setBrush(KisNodeViewColorScheme::instance()->colorFromLabelIndex(i.data(KisNodeModel::ColorLabelIndexRole).toInt()));
                p->drawEllipse(r.center(),7,7);
            }
        }
        p->restore();
    }
    bool editorEvent(QEvent *event,QAbstractItemModel *,const QStyleOptionViewItem &option,const QModelIndex &index) override {
        if(event->type()!=QEvent::MouseButtonPress && event->type()!=QEvent::MouseButtonRelease && event->type()!=QEvent::MouseButtonDblClick) return false;
        auto mouse=static_cast<QMouseEvent*>(event);
        if(mouse->button()!=Qt::LeftButton)return false;
        for(int c=0;c<5;++c)if(controlRect(option.rect,c).contains(mouse->pos())) {
            if(event->type()==QEvent::MouseButtonRelease && activateControl)activateControl(index,c,mouse->globalPos());
            return true;
        }
        return false;
    }
    bool helpEvent(QHelpEvent *event,QAbstractItemView *view,const QStyleOptionViewItem &option,const QModelIndex &index) override {
        const QStringList names{tr("Show / hide layer"),tr("Lock / unlock layer"),tr("Inherit alpha from lower layers in this group"),tr("Lock alpha (preserve transparency)"),tr("Layer colour label")};
        for(int c=0;c<5;++c)if(controlRect(option.rect,c).contains(event->pos())) {
            QToolTip::showText(event->globalPos(),names[c],view);return true;
        }
        return QStyledItemDelegate::helpEvent(event,view,option,index);
    }
private:
    mutable QCache<qint64,QPixmap> previews;
};
class Palette : public QFrame {
public:
    Palette(SkritaWorkspace *w, KisViewManager *v) : QFrame(w->overlayParent()), workspace(w), view(v) {
        SkritaVisual::apply(this); setStyleSheet(styleSheet()+QStringLiteral("QToolButton,QPushButton,QSpinBox,QComboBox {border-radius:0;} QSpinBox::up-button,QSpinBox::down-button {width:22px;} QToolButton:disabled,QPushButton:disabled {color:#979b9d;} QSpinBox:disabled {color:#979b9d;background:#e4e5e4;}")); setFrameShape(QFrame::NoFrame); setAutoFillBackground(true);
        setAccessibleName(tr("Layers"));
        auto layout = new QVBoxLayout(this); layout->setContentsMargins(6,3,6,6); layout->setSpacing(3);
        auto top = new QHBoxLayout;
        grip = new QLabel(tr("Layers"), this); grip->setToolTip(tr("Drag to move layers")); grip->setFocusPolicy(Qt::StrongFocus); grip->setMinimumHeight(44); grip->installEventFilter(this);
        top->addWidget(grip,1);
        auto *newGroup=new QPushButton(tr("New group"),this);newGroup->setMinimumHeight(44);
        newGroup->setObjectName(QStringLiteral("skrita_new_group"));newGroup->setAccessibleName(tr("New group"));newGroup->setToolTip(tr("Create an empty layer group"));
        top->addWidget(newGroup);bindNative(newGroup,"add_new_group_layer");
        connect(newGroup,&QPushButton::clicked,this,[this]{native("add_new_group_layer");});
        auto close = new QToolButton(this);close->setIcon(SkritaVisual::icon(SkritaVisual::Close)); close->setFixedSize(44,44);
        close->setAccessibleName(tr("Hide layers")); top->addWidget(close); layout->addLayout(top);
        connect(close, &QToolButton::clicked, this, [this]{ hide(); workspace->saveOverlay(QStringLiteral("layers")); });
        tree = new LayerTree(this); tree->setHeaderHidden(true); auto *rows=new Rows(tree); tree->setItemDelegate(rows);
        rows->activateControl=[this](const QModelIndex &index,int control,QPoint position) {
            if(!selectIndex(index))return;
            if(control==4) { QMenu labels(this); styleMenu(&labels); addColorLabels(&labels,false); labels.exec(position); }
            else toggleProperty(Rows::properties()[control]);
        };
        tree->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(tree,&QWidget::customContextMenuRequested,this,[this](const QPoint &position){
            const QModelIndex index=tree->indexAt(position);
            if(!selectIndex(index))return;
            showContextMenu(tree->viewport()->mapToGlobal(position));
        });
        tree->setSelectionMode(QAbstractItemView::SingleSelection); tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
        // Native model validates hierarchy and routes drops through undoable node insertion.
        tree->setDragDropMode(QAbstractItemView::InternalMove); tree->setDefaultDropAction(Qt::MoveAction);
        tree->setObjectName(QStringLiteral("skrita_layer_tree"));tree->setAccessibleName(tr("Document layers")); tree->setIndentation(16);tree->setUniformRowHeights(true);
        tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        tree->setIconSize(QSize(48,48));
        opacity = new OpacitySpinBox(this); opacity->setRange(0,100); opacity->setSuffix(tr(" %")); opacity->setMinimumHeight(44);
        opacity->setObjectName(QStringLiteral("skrita_layer_opacity_percent"));
        opacity->setAccessibleName(tr("Layer opacity percent")); opacity->setKeyboardTracking(false);
        opacitySlider = new OpacitySlider(this); opacitySlider->setRange(0,100); opacitySlider->setMinimumSize(48,44);
        opacitySlider->setObjectName(QStringLiteral("skrita_layer_opacity_slider"));
        opacitySlider->setAccessibleName(tr("Layer opacity")); opacitySlider->setToolTip(tr("Layer opacity")); opacitySlider->installEventFilter(this);
        opacitySlider->setStyleSheet(QStringLiteral("QSlider::groove:horizontal {height:6px;background:#c5c9ca;border-radius:0px;} QSlider::handle:horizontal {width:24px;margin:-12px 0;background:#f7f7f6;border:1px solid #7894a7;border-radius:0px;} QSlider::sub-page:horizontal {background:#8da5b6;border-radius:0px;}"));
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
        auto *remove=button(tr("Delete layer"), SkritaVisual::Remove, [this]{ deleteLayer(); });
        remove->setIcon(trashIcon()); remove->setObjectName(QStringLiteral("skrita_delete_layer")); deleteButtons.append(remove);
        bindNative(button(tr("Duplicate layer"), SkritaVisual::Duplicate, [this]{ native("duplicatelayer"); }), "duplicatelayer");
        auto *more=button(tr("Layer actions"), SkritaVisual::More, []{});
        auto *menu=new QMenu(more);styleMenu(menu);
        raiseAction = menu->addAction(SkritaVisual::icon(SkritaVisual::Up),tr("Raise layer"),this,[this]{ if(raiseAction->isEnabled() && valid()) view->nodeManager()->raiseNode(); });
        lowerAction = menu->addAction(SkritaVisual::icon(SkritaVisual::Down),tr("Lower layer"),this,[this]{ if(lowerAction->isEnabled() && valid()) view->nodeManager()->lowerNode(); });
        renameAction = menu->addAction(SkritaVisual::icon(SkritaVisual::Rename),tr("Rename layer"),this,[this]{
            if(valid() && renameAction->isEnabled()) { pages->setCurrentIndex(0); tree->setFocus(); tree->edit(tree->currentIndex()); }
        });
        visibilityAction = menu->addAction(SkritaVisual::icon(SkritaVisual::Eye),tr("Toggle visibility"),this,[this]{ toggleProperty(KisLayerPropertiesIcons::visible); });
        addStructuralActions(menu);
        addColorLabels(menu);
        addSkritaLayerExtras(menu,view);
        menu->addAction(tr("Advanced layer controls"),this,[this]{ pages->setCurrentIndex(1); sync(); });
        connect(menu,&QMenu::aboutToShow,this,[this]{sync();});
        more->setMenu(menu);more->setPopupMode(QToolButton::InstantPopup);
        layout->addWidget(new QLabel(tr("Opacity"),this)); layout->addLayout(opacityRow);
        pages = new QStackedWidget(this); pages->setObjectName(QStringLiteral("skrita_layer_pages"));
        pages->addWidget(tree); layout->addWidget(pages,1);
        if(auto *background=createSkritaBackgroundButton(this,view))layout->addWidget(background);
        auto *advanced = new QWidget(pages);
        auto *advancedLayout = new QVBoxLayout(advanced); advancedLayout->setContentsMargins(0,0,0,0); advancedLayout->setSpacing(3);
        auto *back = new QPushButton(tr("Back to layers"), advanced); back->setMinimumHeight(44);
        connect(back,&QPushButton::clicked,this,[this]{pages->setCurrentIndex(0);}); advancedLayout->addWidget(back);
        auto *scroll = new QScrollArea(advanced); scroll->setWidgetResizable(true); scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->verticalScrollBar()->setStyleSheet(QStringLiteral("QScrollBar:vertical {background:#e5e6e5;width:20px;margin:0;} QScrollBar::handle:vertical {background:#b6bdbf;min-height:44px;border-radius:0px;} QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical {height:0;} QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical {background:transparent;}"));
        advancedLayout->addWidget(scroll,1);
        auto *controls = new QWidget(scroll); SkritaVisual::apply(controls); controls->setStyleSheet(controls->styleSheet()+QStringLiteral("QToolButton,QPushButton,QSpinBox,QComboBox {border-radius:0;} QPushButton:disabled,QCheckBox:disabled {color:#979b9d;}")); controls->setAutoFillBackground(true); scroll->viewport()->setPalette(palette()); auto *form = new QVBoxLayout(controls); form->setContentsMargins(0,0,0,0); form->setSpacing(3);
        blend = new KisCompositeOpComboBox(controls); blend->setMinimumHeight(44); blend->setMinimumWidth(0);
        blend->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon); blend->setMinimumContentsLength(1);
        blend->setStyleSheet(QStringLiteral("QComboBox {color:#45484a;background:#f7f7f6;border:1px solid #b8bbbb;border-radius:0px;padding:3px;} QComboBox:disabled {color:#979b9d;background:#e4e5e4;}"));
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
            if(QByteArray(id)=="remove_layer")deleteButtons.append(b);else bindNative(b,id);
            connect(b,&QPushButton::clicked,this,[this,id]{native(id);}); return b;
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
            scheduleBind();
        });
        connect(w,&SkritaWorkspace::cancelInteractions,this,[this]{ cancel(); },Qt::DirectConnection);
        connect(w,&SkritaWorkspace::workspaceActiveChanged,this,[this](bool active){ if(active) scheduleBind(); });
        connect(view->nodeManager(),&KisNodeManager::sigUiNeedChangeActiveNode,this,[this](KisNodeSP){ scheduleSync(); });
        bind();
    }
    ~Palette() override {
        tree->cancelDrag();
        tree->setModel(nullptr);
        delete model;
        model=nullptr;
        adapter.reset();
    }
    bool valid() const {
        return workspace && view && document && document==workspace->activeDocument() && view->document()==document
            && view->image() && document->image()==view->image() && (!model || boundImage==view->image());
    }
    static void styleMenu(QMenu *menu) {
        SkritaVisual::apply(menu);
        menu->setToolTipsVisible(true);
        menu->setStyleSheet(menu->styleSheet()+QStringLiteral("QMenu {background:#f1f1f0;color:#45484a;border:1px solid #b4b7b7;border-radius:0;} QMenu::item {min-height:36px;padding:0 16px;} QMenu::item:selected {background:#d3e3ed;} QMenu::item:disabled {color:#979b9d;} QSpinBox {border-radius:0;} QSpinBox::up-button,QSpinBox::down-button {width:22px;}"));
    }
    bool selectIndex(const QModelIndex &index) {
        if(!valid() || !model || !index.isValid() || index.model()!=model)return false;
        auto node=model->nodeFromIndex(index);
        if(!node || !node->parent())return false;
        cancelOpacityDrag();
        tree->setCurrentIndex(index);
        // CurrentChanged is not emitted when right-clicking the current row.
        if(view->nodeManager()->activeNode()!=node)model->setData(index,true,KisNodeModel::ActiveRole);
        view->nodeManager()->slotSetSelectedNodes(KisNodeList{node});
        sync();return view->nodeManager()->activeNode()==node;
    }
    QString deleteDisabledReason() const {
        if(!valid() || !model)return tr("Open a drawing to delete layers.");
        auto node=view->nodeManager()->activeNode();
        if(!document->isReadWrite())return tr("This drawing is read-only.");
        if(!node || !node->parent())return tr("Select a layer to delete.");
        if(!node->isEditable(false))return tr("Unlock this layer and its parent group to delete it.");
        return QString();
    }
    void deleteLayer() {
        if(!deleteDisabledReason().isEmpty())return;
        // The docker owns remove_layer and its canvas gate. Calling the same
        // native manager operation works even when that docker is hidden.
        // RemoveNodeHelper replaces a deleted final layer with an empty paint
        // layer in this same undo operation; never leave an unusable document.
        auto node=view->nodeManager()->activeNode();
        view->nodeManager()->slotSetSelectedNodes(KisNodeList{node});
        view->nodeManager()->removeSingleNode(node);
        scheduleSync();
    }
    void addStructuralActions(QMenu *menu) {
        menu->addSeparator();
        const QList<QPair<QString,QByteArray>> commands{
            {tr("New paint layer"),"add_new_paint_layer"},{tr("New empty group"),"add_new_group_layer"},
            {tr("Group selected layer"),"create_quick_group"},{tr("Ungroup"),"quick_ungroup"},
            {tr("Duplicate layer"),"duplicatelayer"},{tr("Merge with layer below / group"),"merge_layer"}};
        for(const auto &command:commands) {
            auto *action=menu->addAction(command.first,this,[this,id=command.second]{native(id.constData());});
            connect(menu,&QMenu::aboutToShow,action,[this,action,id=command.second]{
                action->setEnabled(valid() && nativeEnabled(view->actionCollection()->action(QString::fromLatin1(id)),view->nodeManager()->activeNode()));
            });
        }
        auto *remove=menu->addAction(trashIcon(),tr("Delete layer"),this,[this]{deleteLayer();});
        remove->setObjectName(QStringLiteral("skrita_delete_layer_action"));
        connect(menu,&QMenu::aboutToShow,remove,[this,remove]{
            const QString reason=deleteDisabledReason();remove->setEnabled(reason.isEmpty());
            remove->setToolTip(reason.isEmpty()?tr("Delete the selected layer. Deleting the last layer creates an empty paint layer; Undo restores it."):reason);
        });
    }
    void addColorLabels(QMenu *menu,bool submenu=true) {
        auto *labels=submenu?menu->addMenu(tr("Colour label")):menu;styleMenu(labels);
        labels->setObjectName(QStringLiteral("skrita_layer_color_labels"));
        const auto colors=KisNodeViewColorScheme::instance()->allColorLabels();
        const QStringList names{tr("None"),tr("Blue"),tr("Green"),tr("Yellow"),tr("Orange"),tr("Brown"),tr("Red"),tr("Purple"),tr("Grey")};
        for(int label=0;label<colors.size();++label) {
            QPixmap swatch(20,20);swatch.fill(colors[label]);
            auto *action=labels->addAction(QIcon(swatch),label<names.size()?names[label]:tr("Colour %1").arg(label));
            action->setObjectName(QStringLiteral("skrita_layer_color_label_%1").arg(label));action->setCheckable(true);
            connect(labels,&QMenu::aboutToShow,action,[this,action,label]{
                auto node=valid()?view->nodeManager()->activeNode():KisNodeSP();
                action->setEnabled(node && document->isReadWrite());action->setChecked(node && node->colorLabelIndex()==label);
            });
            connect(action,&QAction::triggered,this,[this,label]{
                if (!valid()) return;
                auto node=view->nodeManager()->activeNode();
                if(!node || !document->isReadWrite() || node->colorLabelIndex()==label)return;
                KisNodeCommandsAdapter commands(view);commands.applyOneCommandAsync(new ColorLabelCommand(node,label));
            });
        }
    }
    void showContextMenu(const QPoint &position) {
        if(!valid())return;
        const auto node=view->nodeManager()->activeNode();if(!node)return;
        QMenu menu(this);menu.setObjectName(QStringLiteral("skrita_layer_context_menu"));styleMenu(&menu);
        auto *title=menu.addAction(node->name());title->setEnabled(false);
        auto *opacityAction=new QWidgetAction(&menu);
        auto *controls=new QWidget(&menu);auto *row=new QHBoxLayout(controls);row->setContentsMargins(8,3,8,3);
        row->addWidget(new QLabel(tr("Opacity"),controls));
        auto *percent=new OpacitySpinBox(controls);percent->setRange(0,100);percent->setSuffix(tr(" %"));percent->setMinimumHeight(44);
        percent->setKeyboardTracking(false);percent->setObjectName(QStringLiteral("skrita_context_opacity_percent"));percent->setAccessibleName(tr("Layer opacity percent"));
        percent->setValue(qRound(node->opacity()*100.0/255));percent->setEnabled(opacitySupported(node));row->addWidget(percent);
        auto *slider=new OpacitySlider(controls);slider->setRange(0,100);slider->setValue(percent->value());slider->setMinimumSize(60,44);
        slider->setObjectName(QStringLiteral("skrita_context_opacity_slider"));slider->setAccessibleName(tr("Layer opacity"));slider->setEnabled(opacitySupported(node));row->addWidget(slider,1);
        const auto commit=[this,node](int value){
            if(valid() && view->nodeManager()->activeNode()==node && opacitySupported(node))view->nodeManager()->setNodeOpacity(node,qRound(value*255.0/100));
        };
        connect(percent,&QSpinBox::editingFinished,controls,[percent,commit]{commit(percent->value());});
        connect(percent,QOverload<int>::of(&QSpinBox::valueChanged),slider,&QSlider::setValue);
        connect(slider,&QSlider::valueChanged,controls,[percent,slider,commit](int value){
            QSignalBlocker blocker(percent);percent->setValue(value);if(!slider->isSliderDown())commit(value);
        });
        connect(slider,&QSlider::sliderReleased,controls,[slider,commit]{commit(slider->value());});
        opacityAction->setDefaultWidget(controls);menu.addAction(opacityAction);
        const QStringList names{tr("Visible"),tr("Locked"),tr("Inherit alpha"),tr("Lock alpha")};const auto ids=Rows::properties();
        const auto props=node->sectionModelProperties();
        for(int c=0;c<ids.size();++c) {
            auto *action=menu.addAction(names[c],this,[this,id=ids[c]]{toggleProperty(id);});action->setCheckable(true);action->setEnabled(false);
            for(const auto &prop:props)if(prop.id==ids[c].id()) {action->setChecked(prop.state.toBool());action->setEnabled(c<2 || node->isEditable(false));break;}
        }
        menu.addAction(tr("Rename layer"),this,[this]{tree->edit(tree->currentIndex());})->setEnabled(node->isEditable(false));
        menu.addAction(tr("Raise layer"),this,[this]{if(valid())view->nodeManager()->raiseNode();})->setEnabled(raiseAction->isEnabled());
        menu.addAction(tr("Lower layer"),this,[this]{if(valid())view->nodeManager()->lowerNode();})->setEnabled(lowerAction->isEnabled());
        addStructuralActions(&menu);addColorLabels(&menu);addSkritaLayerExtras(&menu,view);
        menu.exec(position);
    }
    void scheduleSync() {
        if (syncPending) return;
        syncPending = true;
        QTimer::singleShot(0,this,[this]{syncPending=false;sync();});
    }
    void scheduleBind() {
        if (bindPending) return;
        bindPending = true;
        QTimer::singleShot(0,this,[this]{bindPending=false;bind();});
    }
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
        if(QByteArray(id)=="remove_layer") { deleteLayer();return; }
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
        auto *nextDocument=workspace->activeDocument();
        if(model && nextDocument==document && valid() && boundImage==view->image()) {scheduleSync();return;}
        cancel();
        tree->setModel(nullptr); delete model; model=nullptr; adapter.reset(); validatedBlendSpace=nullptr;selectedBlendId.clear();
        document=workspace->activeDocument();boundImage=view ? view->image() : KisImageWSP();
        bool ok=document && view && boundImage && view->document()==document; tree->setEnabled(ok); opacity->setEnabled(ok);
        if(!ok) { sync(); return; }
        auto shape=dynamic_cast<KisShapeController*>(document->shapeController()); if(!shape) { sync(); return; }
        adapter.reset(new KisSelectionActionsAdapter(view->selectionManager()));
        model=new KisNodeModel(this); model->setPreferredThumnalSize(48); model->setDummiesFacade(shape,view->image(),shape,adapter.get(),view->nodeManager());
        model->setIdleTaskManager(view->idleTasksManager()); tree->setModel(model);
        connect(tree->selectionModel(),&QItemSelectionModel::currentChanged,this,[this](const QModelIndex &i){
            if(!valid() || !model || !i.isValid()) return;
            auto node=model->nodeFromIndex(i); if(!node) return;
            view->nodeManager()->slotSetSelectedNodes(KisNodeList{node});
            if(view->nodeManager()->activeNode()!=node)model->setData(i,true,KisNodeModel::ActiveRole);
            scheduleSync();
        });
        connect(model,&QAbstractItemModel::dataChanged,this,[this](const QModelIndex &first,const QModelIndex &last){
            const QModelIndex active=tree->currentIndex();
            if(!active.isValid() || (active.parent()==first.parent() && active.row()>=first.row() && active.row()<=last.row()))scheduleSync();
        });
        connect(model,&QAbstractItemModel::modelReset,this,[this]{scheduleSync();});
        connect(model,&QAbstractItemModel::rowsInserted,this,[this](const QModelIndex &parent){tree->expand(parent);scheduleSync();});
        connect(model,&QAbstractItemModel::rowsRemoved,this,[this]{scheduleSync();});
        tree->expandAll(); sync();
    }
    void bindNative(QAbstractButton *button, const char *id) {
        auto *action = view->actionCollection()->action(QString::fromLatin1(id));
        nativeButtons.append(qMakePair(button,action));
        if(action) connect(action,&QAction::changed,this,[this]{scheduleSync();});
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
        scheduleSync();
    }
    void sync() {
        const bool context = valid() && model;
        auto node = context ? view->nodeManager()->activeNode() : KisNodeSP();
        const bool nodeChanged=watchedOpacityNode!=node.data();
        if(nodeChanged) {
            disconnect(opacityConnection); watchedOpacityNode = node.data();
            if(node) opacityConnection = connect(node.data(),&KisNode::opacityChanged,this,[this]{scheduleSync();});
        }
        if (opacitySlider->isSliderDown() && node != opacityDragNode) cancelOpacityDrag();
        const bool editable = node && node->isEditable(false);
        opacity->setEnabled(opacitySupported(node)); opacitySlider->setEnabled(opacitySupported(node));
        blend->setEnabled(false);
        for(const auto &binding:nativeButtons) binding.first->setEnabled(context && nativeEnabled(binding.second,node));
        const QString deleteReason=deleteDisabledReason();
        for(auto *button:deleteButtons) {
            button->setEnabled(deleteReason.isEmpty());
            button->setToolTip(deleteReason.isEmpty()?tr("Delete layer (Undo restores it). Deleting the last layer creates an empty paint layer."):deleteReason);
            button->setAccessibleDescription(button->toolTip());
        }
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
        const QModelIndex index=model->indexFromNode(node);
        // Keep the model's activation marker aligned after native/external
        // selection changes. Otherwise ActiveRole may reject a later click as
        // unchanged even though the node manager is on a different layer.
        if(index.isValid() && !index.data(KisNodeModel::ActiveRole).toBool())model->setData(index,true,KisNodeModel::ActiveRole);
        if(index!=tree->currentIndex()) {QSignalBlocker block(tree->selectionModel());tree->setCurrentIndex(index);}
        if(!opacitySlider->isSliderDown() && (nodeChanged || !opacity->hasFocus() || !opacityDirty)) {
            const int percent = qRound(node->opacity()*100.0/255);
            QSignalBlocker spin(opacity), slider(opacitySlider); opacity->setValue(percent); opacitySlider->setValue(percent); opacityDirty=false;
        }
        const auto *op = node->compositeOp();
        auto *group = dynamic_cast<KisGroupLayer*>(node.data());
        if(opacitySupported(node) && op) {
            // Validation rebuilds the categorized native list. Only perform it
            // when that page is shown and the color space actually changes.
            if(pages->currentIndex()==1) {
                QSignalBlocker blockBlend(blend);
                if(validatedBlendSpace!=op->colorSpace()) {blend->validate(op->colorSpace());validatedBlendSpace=op->colorSpace();selectedBlendId.clear();}
                if(selectedBlendId!=op->id()) {blend->selectCompositeOp(KoCompositeOpRegistry::instance().getKoID(op->id()));selectedBlendId=op->id();}
                blend->setEnabled(!group || !group->passThroughMode());
            }
        }
        // Match the native command's meaning, especially when a group is selected.
        mergeButton->setText(group ? tr("Merge group") : tr("Merge with layer below"));
        mergeButton->setAccessibleName(mergeButton->text());
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.fillRect(rect(),QColor("#ededec"));p.setPen(QColor("#b4b7b7"));p.drawRect(rect().adjusted(0,0,-1,-1));
    }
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
    KisImageWSP boundImage;
    KisNodeModel *model=nullptr; std::unique_ptr<KisSelectionActionsAdapter> adapter;
    QPointer<KisNode> watchedOpacityNode; QMetaObject::Connection opacityConnection;
    KisNodeSP opacityDragNode; // Cleared on release, cancellation or document/selection changes.
    LayerTree *tree; QSpinBox *opacity; OpacitySlider *opacitySlider;
    KisCompositeOpComboBox *blend; QStackedWidget *pages; QPushButton *mergeButton;
    QAction *raiseAction, *lowerAction, *renameAction, *visibilityAction;
    QList<QPair<QAbstractButton*,QAction*>> nativeButtons;
    QList<QAbstractButton*> deleteButtons;
    const KoColorSpace *validatedBlendSpace=nullptr;QString selectedBlendId;
    bool syncPending=false,bindPending=false;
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
