// SPDX-License-Identifier: GPL-2.0-or-later
#include "SkritaLayers.h"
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
        QSize s = QStyledItemDelegate::sizeHint(o, i); s.setHeight(44); return s;
    }
protected:
    void initStyleOption(QStyleOptionViewItem *o, const QModelIndex &i) const override {
        QStyledItemDelegate::initStyleOption(o, i);
        const QImage thumb = qvariant_cast<QImage>(i.data(KisNodeModel::BeginThumbnailRole + 36));
        o->icon = QIcon(QPixmap::fromImage(thumb)); o->decorationSize = QSize(36,36);
        if (i.data(KisNodeModel::ShouldGrayOutRole).toBool()) o->text += QStringLiteral(" (hidden)");
    }
};
class Palette : public QFrame {
public:
    Palette(SkritaWorkspace *w, KisViewManager *v) : QFrame(w->overlayParent()), workspace(w), view(v) {
        setFrameShape(QFrame::StyledPanel); setAutoFillBackground(true);
        auto layout = new QVBoxLayout(this); layout->setContentsMargins(8,8,8,8);
        auto top = new QHBoxLayout;
        grip = new QLabel(tr("Layers"), this); grip->setToolTip(tr("Drag to move layers")); grip->setFocusPolicy(Qt::StrongFocus); grip->setMinimumHeight(44); grip->installEventFilter(this);
        top->addWidget(grip); auto close = new QPushButton(tr("×"), this); close->setFixedSize(44,44);
        close->setAccessibleName(tr("Hide layers")); top->addWidget(close); layout->addLayout(top);
        connect(close, &QPushButton::clicked, this, [this]{ hide(); workspace->saveOverlay(QStringLiteral("layers")); });
        tree = new LayerTree(this); tree->setHeaderHidden(true); tree->setItemDelegate(new Rows(tree));
        tree->setSelectionMode(QAbstractItemView::SingleSelection); tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
        // Native model validates hierarchy and routes drops through undoable node insertion.
        tree->setDragDropMode(QAbstractItemView::InternalMove); tree->setDefaultDropAction(Qt::MoveAction);
        tree->setAccessibleName(tr("Document layers")); layout->addWidget(tree,1);
        opacity = new QSpinBox(this); opacity->setRange(0,100); opacity->setSuffix(tr("% opacity")); opacity->setMinimumHeight(44);
        opacity->setKeyboardTracking(false); layout->addWidget(opacity);
        connect(opacity, &QSpinBox::editingFinished, this, [this]{ if (valid() && view->nodeManager()->activeNode()) view->nodeManager()->setNodeOpacity(view->nodeManager()->activeNode(), qRound(opacity->value()*255.0/100)); });
        auto buttons = new QGridLayout; layout->addLayout(buttons);
        int n = 0;
        auto button = [this,buttons,&n](const QString &label, auto fn) {
            auto b = new QPushButton(label,this); b->setMinimumHeight(44); b->setFocusPolicy(Qt::NoFocus);
            buttons->addWidget(b,n/2,n%2); ++n; connect(b,&QPushButton::clicked,this,fn);
        };
        button(tr("Add"), [this]{ native("add_new_paint_layer"); });
        button(tr("Delete"), [this]{ native("remove_layer"); });
        button(tr("Duplicate"), [this]{ native("duplicatelayer"); });
        button(tr("Rename"), [this]{ if(valid()) { tree->setFocus(); tree->edit(tree->currentIndex()); } });
        button(tr("Raise"), [this]{ if(valid()) view->nodeManager()->raiseNode(); });
        button(tr("Lower"), [this]{ if(valid()) view->nodeManager()->lowerNode(); });
        button(tr("Visibility"), [this]{
            if(!valid()) return;
            auto node = view->nodeManager()->activeNode();
            if(!node) return;
            auto props = node->sectionModelProperties();
            for(auto &p : props) if(p.id == KisLayerPropertiesIcons::visible.id()) p.state = !p.state.toBool();
            view->nodeManager()->trySetNodeProperties(node, view->image(), props);
        });
        button(tr("Advanced"), [this]{ workspace->restoreNormalWorkspace(); });
        connect(w,&SkritaWorkspace::documentContextChanged,this,[this]{ bind(); });
        connect(w,&SkritaWorkspace::cancelInteractions,this,[this]{ cancel(); },Qt::DirectConnection);
        connect(w,&SkritaWorkspace::workspaceActiveChanged,this,[this](bool active){ if(active) bind(); });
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
    if(!workspace->registerOverlay(QStringLiteral("layers"),palette,QRect(qMax(0,width-248),72,232,540),toggle)) { delete palette; return nullptr; }
    return palette;
}
