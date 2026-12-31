// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef SKRITA_LAYER_EXTRAS_H
#define SKRITA_LAYER_EXTRAS_H

// Header-only: the layer palette owns these widgets and no extra moc target is needed.
#include <KisDocument.h>
#include <KisMainWindow.h>
#include <KisViewManager.h>
#include <KoColor.h>
#include <kactioncollection.h>
#include <kis_image.h>
#include <kis_layer_properties_icons.h>
#include <kis_layer_utils.h>
#include <kis_node.h>
#include <kis_node_manager.h>
#include <filter/kis_filter_registry.h>

#include <QAction>
#include <QColorDialog>
#include <QCoreApplication>
#include <QEvent>
#include <QIcon>
#include <QMap>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStringList>
#include <QTimer>
#include <QVector>

namespace SkritaLayerExtras {
inline QString text(const char *source)
{
    return QCoreApplication::translate("SkritaLayerExtras", source);
}

inline KisImageSP editableImage(KisViewManager *view)
{
    if (!view || !view->document() || !view->document()->isReadWrite()) return {};
    KisImageSP image = view->image();
    return image && view->document()->image().data() == image.data() ? image : KisImageSP();
}

inline void setBackground(KisViewManager *view, const QColor &color)
{
    const KisImageSP image = editableImage(view);
    if (!image || !color.isValid()) return;
    // Preserve the image's actual projection colour space/profile.
    KoColor background = image->defaultProjectionColor();
    background.fromQColor(color);
    if (!(background == image->defaultProjectionColor()))
        KisLayerUtils::changeImageDefaultProjectionColor(image, background);
}

inline void chooseBackground(KisViewManager *view)
{
    const KisImageSP image = editableImage(view);
    if (!image) return;
    const QPointer<KisViewManager> guardedView(view);
    const QPointer<KisDocument> document(view->document());
    const KisImageWSP originalImage(image);
    // A transient context menu must never own the dialog's lifetime.
    auto *dialog = new QColorDialog(image->defaultProjectionColor().toQColor(),
                                   view->mainWindowAsQWidget());
    dialog->setObjectName(QStringLiteral("skrita_background_dialog"));
    dialog->setWindowTitle(text("Canvas background colour"));
    dialog->setOption(QColorDialog::ShowAlphaChannel, true);
    dialog->setOption(QColorDialog::DontUseNativeDialog, true);
    dialog->setWindowModality(Qt::WindowModal);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setStyleSheet(QStringLiteral("QPushButton,QLineEdit,QSpinBox {border-radius:0px;}"));
    QObject::connect(dialog, &QColorDialog::accepted, dialog,
                     [guardedView, document, originalImage, dialog] {
        if (!guardedView || !document || guardedView->document() != document) return;
        const KisImageSP current = editableImage(guardedView);
        if (!current || current != originalImage.toStrongRef()) return;
        setBackground(guardedView, dialog->selectedColor());
    });
    // No preview mutations: Cancel creates neither a command nor a dirty document.
    dialog->show();
}

inline QIcon backgroundIcon(const QColor &color)
{
    QIcon icon;
    for (int scale : {1, 2, 3}) {
        QPixmap pixmap(24 * scale, 24 * scale);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        for (int y = 0; y < 24; y += 6)
            for (int x = 0; x < 24; x += 6)
                painter.fillRect(x, y, 6, 6, (x / 6 + y / 6) % 2
                                 ? QColor("#c7cbcd") : QColor("#f7f7f6"));
        painter.fillRect(QRect(0, 0, 24, 24), color);
        painter.setPen(QColor("#858b8e"));
        painter.drawRect(QRectF(.5, .5, 23, 23));
        painter.end();
        icon.addPixmap(pixmap);
    }
    return icon;
}

class BackgroundButton : public QPushButton
{
public:
    BackgroundButton(QWidget *parent, KisViewManager *view)
        : QPushButton(parent), m_view(view)
    {
        setObjectName(QStringLiteral("skrita_background_button"));
        setAccessibleName(SkritaLayerExtras::text("Canvas background colour"));
        setFocusPolicy(Qt::StrongFocus);
        setMinimumHeight(36);
        setIconSize(QSize(24, 24));
        setStyleSheet(QStringLiteral(
            "QPushButton {color:#45484a;background:#f1f1f0;border:1px solid #b4b7b7;"
            "border-radius:0px;padding:4px 6px;text-align:left;}"
            "QPushButton:hover {background:#dedfdf;}"
            "QPushButton:pressed {background:#d3e3ed;}"
            "QPushButton:focus {border:1px dotted #566f80;}"
            "QPushButton:disabled {color:#979b9d;}"));
        connect(this, &QPushButton::clicked, this, [this] { chooseBackground(m_view); });
        if (view && view->mainWindow()) {
            connect(view->mainWindow(), &KisMainWindow::activeViewChanged, this, [this] {
                bind();
                // Native view changes can precede canvas initialization.
                QTimer::singleShot(0, this, [this] { bind(); });
            });
        }
        if (view) connect(view, &QObject::destroyed, this, [this] { bind(); });
        bind();
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QPushButton::showEvent(event);
        bind();
    }

private:
    void bind()
    {
        QObject::disconnect(m_modified);
        QObject::disconnect(m_colorSpace);
        const KisImageSP image = editableImage(m_view);
        if (image) {
            m_modified = connect(image.data(), &KisImage::sigImageModified, this, [this] { sync(); });
            m_colorSpace = connect(image.data(), &KisImage::sigColorSpaceChanged, this, [this] { sync(); });
        }
        sync();
    }

    void sync()
    {
        const KisImageSP image = editableImage(m_view);
        setEnabled(bool(image));
        if (!image) {
            setText(SkritaLayerExtras::text("Background"));
            setIcon(QIcon());
            setToolTip(SkritaLayerExtras::text("Open an editable document to set its canvas background colour."));
            return;
        }
        const QColor color = image->defaultProjectionColor().toQColor();
        const QString description = color.alpha() == 0 ? SkritaLayerExtras::text("Transparent")
            : color.alpha() == 255 ? color.name().toUpper()
            : SkritaLayerExtras::text("%1, %2% opacity").arg(color.name().toUpper()).arg(qRound(color.alphaF() * 100));
        setText(SkritaLayerExtras::text("Background: %1").arg(description));
        setIcon(backgroundIcon(color));
        setToolTip(SkritaLayerExtras::text("Choose the canvas background colour and opacity. No extra layer is created. "
                        "Set alpha to 0 for transparency. This colour is part of the saved image."));
    }

    QPointer<KisViewManager> m_view;
    QMetaObject::Connection m_modified;
    QMetaObject::Connection m_colorSpace;
};

enum class Context { Filter, Layer, PaintLayer, FilterMask, InheritAlpha, AlphaLock };

// Proxies keep native action names, shortcuts and enabling untouched. Each menu
// owns its own bindings, so a stack-allocated context menu leaves no connections.
class MenuBindings : public QObject
{
public:
    MenuBindings(QMenu *menu, KisViewManager *view) : QObject(menu), m_view(view)
    {
        connect(menu, &QMenu::aboutToShow, this, [this] { sync(); });
        if (view && view->nodeManager())
            connect(view->nodeManager(), &KisNodeManager::sigUiNeedChangeActiveNode,
                    this, [this] { sync(); });
        if (view && view->mainWindow())
            connect(view->mainWindow(), &KisMainWindow::activeViewChanged,
                    this, [this] { sync(); });
        if (view) connect(view, &QObject::destroyed, this, [this] { sync(); });
    }

    QMenu *submenu(QMenu *parent, const QString &title, const QString &name)
    {
        auto *menu = parent->addMenu(title);
        menu->setObjectName(name);
        menu->setStyleSheet(QStringLiteral(
            "QMenu {background:#f1f1f0;color:#45484a;border:1px solid #b4b7b7;border-radius:0px;}"
            "QMenu::item {min-height:36px;padding:0 16px;border-radius:0px;}"
            "QMenu::item:selected {background:#d3e3ed;}"
            "QMenu::item:disabled {color:#979b9d;}"));
        connect(menu, &QMenu::aboutToShow, this, [this] { sync(); });
        m_submenus.append(menu);
        return menu;
    }

    void add(QMenu *menu, const QString &id, const QString &label, Context context,
             const QString &tip = QString())
    {
        auto *proxy = menu->addAction(label);
        proxy->setObjectName(QStringLiteral("skrita_layer_extra_") + id);
        proxy->setToolTip(tip);
        proxy->setStatusTip(tip);
        proxy->setCheckable(context == Context::InheritAlpha || context == Context::AlphaLock);
        m_entries.append({proxy, id, context});
        if (auto *action = native(id)) {
            proxy->setIcon(action->icon());
            connect(action, &QAction::changed, this, [this] { sync(); });
        }
        connect(proxy, &QAction::triggered, this, [this, id, context] {
            QAction *action = native(id);
            if (!allowed(action, context)) { sync(); return; }
            // The compact layer tree is single-selection. Native bulk actions must
            // never use an old selection left behind in another layer docker.
            const KisNodeSP node = m_view->nodeManager()->activeNode();
            m_view->nodeManager()->slotSetSelectedNodes(KisNodeList{node});
            if (allowed(action, context)) action->trigger();
            sync();
        });
    }

    void addBackground(QMenu *menu)
    {
        auto *background = submenu(menu, text("Canvas background"), QStringLiteral("skrita_background_menu"));
        auto *choose = background->addAction(text("Choose colour and opacity…"));
        choose->setObjectName(QStringLiteral("skrita_background_choose"));
        connect(choose, &QAction::triggered, this, [this] { chooseBackground(m_view); });
        auto *transparent = background->addAction(text("Transparent"));
        transparent->setObjectName(QStringLiteral("skrita_background_transparent"));
        connect(transparent, &QAction::triggered, this, [this] {
            const KisImageSP image = editableImage(m_view);
            if (!image) return;
            QColor color = image->defaultProjectionColor().toQColor();
            color.setAlpha(0);
            setBackground(m_view, color);
        });
        auto *white = background->addAction(text("White"));
        white->setObjectName(QStringLiteral("skrita_background_white"));
        connect(white, &QAction::triggered, this, [this] { setBackground(m_view, QColor(Qt::white)); });
        m_background = background;
    }

    void sync()
    {
        for (const auto &entry : m_entries) {
            const QSignalBlocker blocker(entry.proxy);
            entry.proxy->setEnabled(allowed(native(entry.id), entry.context));
            if (entry.proxy->isCheckable()) {
                const KisNodeSP node = m_view && m_view->nodeManager()
                    ? m_view->nodeManager()->activeNode() : KisNodeSP();
                const KoID &property = entry.context == Context::AlphaLock
                    ? KisLayerPropertiesIcons::alphaLocked : KisLayerPropertiesIcons::inheritAlpha;
                entry.proxy->setChecked(node && KisLayerPropertiesIcons::nodeProperty(node, property, false).toBool());
            }
        }
        // Walk from leaf categories back to their parents.
        for (int i = m_submenus.size() - 1; i >= 0; --i) {
            QMenu *menu = m_submenus[i];
            bool enabled = false;
            for (auto *action : menu->actions())
                enabled |= !action->isSeparator() && action->isEnabled();
            menu->setEnabled(enabled);
        }
        if (m_background) m_background->setEnabled(bool(editableImage(m_view)));
    }

private:
    QAction *native(const QString &id) const
    {
        return m_view && m_view->actionCollection() ? m_view->actionCollection()->action(id) : nullptr;
    }

    bool allowed(QAction *action, Context context) const
    {
        const KisImageSP image = editableImage(m_view);
        if (!image || !action || !action->isEnabled() || !m_view->nodeManager()) return false;
        const KisNodeSP node = m_view->nodeManager()->activeNode();
        if (!node || node->image().data() != image.data() || !node->parent() || !node->isEditable()) return false;
        switch (context) {
        case Context::Filter:
            return node->inherits("KisLayer") && node->hasEditablePaintDevice();
        case Context::Layer:
        case Context::InheritAlpha:
            return node->inherits("KisLayer");
        case Context::PaintLayer:
        case Context::AlphaLock:
            return node->inherits("KisPaintLayer") && node->hasEditablePaintDevice();
        case Context::FilterMask:
            return node->inherits("KisFilterMask");
        }
        return false;
    }

    struct Entry { QAction *proxy; QString id; Context context; };
    QPointer<KisViewManager> m_view;
    QVector<Entry> m_entries;
    QVector<QMenu *> m_submenus;
    QMenu *m_background = nullptr;
};
} // namespace SkritaLayerExtras

inline void addSkritaLayerExtras(QMenu *menu, KisViewManager *view)
{
    if (!menu || menu->property("skrita_layer_extras_added").toBool()) return;
    menu->setProperty("skrita_layer_extras_added", true);
    using namespace SkritaLayerExtras;
    auto *bindings = new MenuBindings(menu, view);
    menu->addSeparator();
    auto *filters = bindings->submenu(menu, text("Adjust colour / filters"), QStringLiteral("skrita_layer_filters"));
    bindings->add(filters, QStringLiteral("krita_filter_hsvadjustment"), text("Hue / Saturation…"), Context::Filter);
    bindings->add(filters, QStringLiteral("krita_filter_levels"), text("Levels…"), Context::Filter);
    bindings->add(filters, QStringLiteral("krita_filter_colorbalance"), text("Colour balance…"), Context::Filter);
    bindings->add(filters, QStringLiteral("krita_filter_desaturate"), text("Desaturate…"), Context::Filter);
    bindings->add(filters, QStringLiteral("krita_filter_gaussian blur"), text("Gaussian blur…"), Context::Filter);
    auto *all = bindings->submenu(filters, text("All filters"), QStringLiteral("skrita_layer_all_filters"));
    QMap<QString, QMenu *> categories;
    QStringList keys = KisFilterRegistry::instance()->keys();
    keys.sort();
    for (const QString &id : keys) {
        const KisFilterSP filter = KisFilterRegistry::instance()->value(id);
        if (!filter) continue;
        const KoID category = filter->menuCategory();
        QMenu *categoryMenu = categories.value(category.id());
        if (!categoryMenu) {
            categoryMenu = bindings->submenu(all, category.name(), QStringLiteral("skrita_layer_filters_") + category.id());
            categories.insert(category.id(), categoryMenu);
        }
        bindings->add(categoryMenu, QStringLiteral("krita_filter_") + id, filter->menuEntry(), Context::Filter);
    }
    filters->addSeparator();
    bindings->add(filters, QStringLiteral("add_new_filter_mask"), text("Add editable filter mask…"), Context::Layer,
                  text("Keep the original layer pixels and adjust the filter later through the mask's properties."));
    bindings->add(filters, QStringLiteral("layer_properties"), text("Edit selected filter mask…"), Context::FilterMask);

    auto *alpha = bindings->submenu(menu, text("Transparency / masks"), QStringLiteral("skrita_layer_masks"));
    bindings->add(alpha, QStringLiteral("add_new_transparency_mask"), text("Add transparency mask"), Context::Layer,
                  text("Paint black on the mask to hide pixels; paint white to reveal them. A selection initializes the mask."));
    bindings->add(alpha, QStringLiteral("split_alpha_into_mask"), text("Move layer alpha into mask"), Context::PaintLayer,
                  text("Extract the selected paint layer's existing transparency into an editable mask."));
    alpha->addSeparator();
    bindings->add(alpha, QStringLiteral("toggle_layer_alpha_lock"), text("Lock transparent pixels"), Context::AlphaLock,
                  text("Paint only where this paint layer already contains pixels."));
    bindings->add(alpha, QStringLiteral("toggle_layer_inherit_alpha"), text("Clip to layers below (inherit alpha)"), Context::InheritAlpha,
                  text("Use the transparency of lower layers in the same group. Group the layers to isolate clipping."));
    bindings->add(alpha, QStringLiteral("create_quick_clipping_group"), text("Create clipping group"), Context::Layer);
    bindings->addBackground(menu);
    bindings->sync();
}

inline QWidget *createSkritaBackgroundButton(QWidget *parent, KisViewManager *view)
{
    return new SkritaLayerExtras::BackgroundButton(parent, view);
}

#endif // SKRITA_LAYER_EXTRAS_H
