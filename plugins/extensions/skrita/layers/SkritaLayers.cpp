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
        SkritaVisual::apply(this); setFrameShape(QFrame::NoFrame); setAutoFillBackground(true);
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
        opacity->setAccessibleName(tr("Layer opacity"));opacity->setKeyboardTracking(false);
        auto *opacityRow=new QHBoxLayout;opacityRow->addWidget(new QLabel(tr("Opacity"),this));opacityRow->addWidget(opacity);
        connect(opacity, &QSpinBox::editingFinished, this, [this]{ if (valid() && view->nodeManager()->activeNode()) view->nodeManager()->setNodeOpacity(view->nodeManager()->activeNode(), qRound(opacity->value()*255.0/100)); });
        auto *buttons = new QHBoxLayout; buttons->setSpacing(0); layout->addLayout(buttons);
        auto button = [this,buttons](const QString &label, SkritaVisual::Symbol symbol, auto fn) {
            auto *b = new QToolButton(this);b->setIcon(SkritaVisual::icon(symbol));b->setIconSize(QSize(22,22));b->setFixedSize(44,44);
            b->setToolTip(label);b->setAccessibleName(label);b->setFocusPolicy(Qt::StrongFocus);
            buttons->addWidget(b);connect(b,&QToolButton::clicked,this,fn);return b;
        };
        button(tr("Add layer"), SkritaVisual::Add, [this]{ native("add_new_paint_layer"); });
        button(tr("Delete layer"), SkritaVisual::Remove, [this]{ native("remove_layer"); });
        button(tr("Duplicate layer"), SkritaVisual::Duplicate, [this]{ native("duplicatelayer"); });
        auto *more=button(tr("Layer actions"), SkritaVisual::More, []{});
        auto *menu=new QMenu(more);SkritaVisual::apply(menu);menu->setStyleSheet(menu->styleSheet()+QStringLiteral("QMenu {background:#f1f1f0;color:#45484a;border:1px solid #b4b7b7;} QMenu::item {min-height:44px;padding:0 16px;} QMenu::item:selected {background:#d3e3ed;}"));
        menu->addAction(SkritaVisual::icon(SkritaVisual::Up),tr("Raise layer"),this,[this]{if(valid())view->nodeManager()->raiseNode();});
        menu->addAction(SkritaVisual::icon(SkritaVisual::Down),tr("Lower layer"),this,[this]{if(valid())view->nodeManager()->lowerNode();});
        menu->addAction(SkritaVisual::icon(SkritaVisual::Rename),tr("Rename layer"),this,[this]{ if(valid()) { tree->setFocus(); tree->edit(tree->currentIndex()); } });
        menu->addAction(SkritaVisual::icon(SkritaVisual::Eye),tr("Toggle visibility"),this,[this]{
            if(!valid()) return;
            auto node=view->nodeManager()->activeNode();if(!node)return;
            auto props=node->sectionModelProperties();
            for(auto &p:props)if(p.id==KisLayerPropertiesIcons::visible.id())p.state=!p.state.toBool();
            view->nodeManager()->trySetNodeProperties(node,view->image(),props);
        });
        menu->addAction(tr("Advanced layer controls"),this,[this]{workspace->restoreNormalWorkspace();});
        more->setMenu(menu);more->setPopupMode(QToolButton::InstantPopup);
        layout->addLayout(opacityRow);layout->addWidget(tree,1);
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
    bool valid() const { return document && document == workspace->activeDocument() && view && view->document() == document; }
    void native(const char *id) { if(valid()) if(auto a=view->actionCollection()->action(QString::fromLatin1(id))) if(a->isEnabled()) a->trigger(); }
    void cancel() {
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
        if(!ok) return;
        auto shape=dynamic_cast<KisShapeController*>(document->shapeController()); if(!shape) return;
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
    void sync() {
        if(!valid() || !model) return;
        auto node=view->nodeManager()->activeNode();
        if(!node) return;
        QSignalBlocker block(tree->selectionModel()); tree->setCurrentIndex(model->indexFromNode(node));
        QSignalBlocker spin(opacity); opacity->setValue(qRound(node->opacity()*100.0/255));
    }
protected:
    void paintEvent(QPaintEvent *) override { QPainter p(this);SkritaVisual::panel(p,rect()); }
    bool eventFilter(QObject *o,QEvent *e) override {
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
    LayerTree *tree; QSpinBox *opacity; QLabel *grip; bool moving=false; QPoint start,origin;
};
}
QWidget *createSkritaLayers(SkritaWorkspace *workspace, KisViewManager *view) {
    if(!workspace || !view || !workspace->overlayParent()) return nullptr;
    auto palette=new Palette(workspace,view); auto toggle=new QAction(QObject::tr("Layers"),palette);
    toggle->setObjectName(QStringLiteral("skrita_toggle_layers"));
    const int width=workspace->overlayParent()->width();
    if(!workspace->registerOverlay(QStringLiteral("layers"),palette,QRect(qMax(0,width-248),qMax(72,workspace->overlayParent()->height()/3),232,352),toggle)) { delete palette; return nullptr; }
    return palette;
}
