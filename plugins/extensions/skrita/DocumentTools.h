// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef SKRITA_DOCUMENT_TOOLS_H
#define SKRITA_DOCUMENT_TOOLS_H

// Header-only shell component. No meta-object code or additional build target.
#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <KConfigGroup>
#include <KSharedConfig>
#include <klocalizedstring.h>
#include <KisDocument.h>
#include <KisViewManager.h>
#include <KisImageBarrierLock.h>
#include <kis_config.h>
#include <kis_config_notifier.h>
#include <kis_group_layer.h>
#include <kis_image.h>
#include <kis_node.h>
#include <kis_paint_layer.h>
#include <kis_processing_applicator.h>
#include <kis_transaction.h>
#include <KoColor.h>
#include <limits>
#include <memory>
#include <vector>

namespace SkritaDocumentTools {

inline KConfigGroup preferences()
{
    // This is exactly the root group used by KisConfig, including inherited
    // settings. Do not create a second, conflicting Skrita autosave preference.
    return KSharedConfig::openConfig()->group(QString());
}

inline void setRecoveryInterval(int seconds)
{
    {
        KisConfig config(false);
        config.setAutoSaveInterval(seconds);
    } // Sync before notifying. Documents reload their cached delay in seconds.
    KisConfigNotifier::instance()->notifyConfigChanged();
}

inline void initializeRecoveryInterval()
{
    const KConfigGroup config = preferences();
    if (!config.hasKey("AutoSaveInterval") && !config.isEntryImmutable("AutoSaveInterval")) {
        setRecoveryInterval(30);
    }
}

inline QString paintLayerProblem(KisNodeSP node)
{
    auto *layer = node ? dynamic_cast<KisPaintLayer *>(node.data()) : nullptr;
    if (!layer || !layer->paintDevice()) return i18n("Select a paint layer to clear.");
    // Visibility is deliberately ignored: hidden artwork is still artwork.
    // isEditable(false) also checks every ancestor's lock.
    if (!node->isEditable(false)) return i18n("Unlock the layer and its parent groups first.");
    if (layer->alphaLocked() || layer->channelLockFlags().count(false)) {
        return i18n("Unlock alpha and all color channels first.");
    }
    if (node->isAnimated()) return i18n("Animated layers cannot be cleared with this action.");
    if (node->childCount()) return i18n("Layers with masks or child nodes cannot be cleared with this action.");
    return QString();
}

struct ClearPlan {
    KisNodeList layers;
    QString problem;
};

inline void collectCanvasLayers(const KisNodeSP &parent, const KisNodeSP &background, ClearPlan &plan)
{
    for (KisNodeSP node = parent->firstChild(); node; node = node->nextSibling()) {
        if (node == background) continue; // Explicitly named in the confirmation.
        if (dynamic_cast<KisGroupLayer *>(node.data())) {
            if (!node->isEditable(false)) {
                plan.problem = i18n("Unlock group “%1” first.", node->name());
                return;
            }
            if (node->isAnimated()) {
                plan.problem = i18n("Animated groups cannot be cleared with this action.");
                return;
            }
            collectCanvasLayers(node, background, plan);
            if (!plan.problem.isEmpty()) return;
        } else {
            const QString problem = paintLayerProblem(node);
            if (!problem.isEmpty()) {
                plan.problem = i18n("Cannot clear “%1”: %2", node->name(), problem);
                return;
            }
            plan.layers.append(node);
        }
    }
}

inline ClearPlan canvasPlan(const KisImageSP &image, KisNodeSP background)
{
    ClearPlan plan;
    if (background && (background->parent().data() != image->root().data() ||
                       !dynamic_cast<KisPaintLayer *>(background.data()) ||
                       background->childCount() || background->isAnimated())) {
        plan.problem = i18n("The chosen background is no longer a plain top-level paint layer.");
        return plan;
    }
    collectCanvasLayers(image->root(), background, plan);
    if (plan.problem.isEmpty() && plan.layers.isEmpty()) {
        plan.problem = i18n("There are no artwork layers to clear after preserving the background.");
    }
    return plan;
}

inline KisNodeList backgroundChoices(const KisImageSP &image)
{
    KisNodeList result { KisNodeSP() }; // Preserve the native canvas color only.
    for (KisNodeSP node = image->root()->firstChild(); node; node = node->nextSibling()) {
        if (dynamic_cast<KisPaintLayer *>(node.data()) && !node->childCount() && !node->isAnimated()) {
            result.append(node);
        }
    }
    return result;
}

// The applicator runs this on the native image scheduler, as one undo macro.
// Each tile transaction captures both pixels and default-pixel changes.
class ClearPixelsCommand : public KUndo2Command {
public:
    explicit ClearPixelsCommand(const KisNodeList &layers) : m_layers(layers) {}

    void redo() override
    {
        if (m_transactions.empty()) {
            for (const KisNodeSP &node : m_layers) {
                KisPaintDeviceSP device = node->paintDevice();
                KisTransaction transaction(device);
                device->clear(); // Whole device: selection and canvas bounds do not limit this.
                KoColor transparent = device->defaultPixel();
                transparent.setOpacity(quint8(0));
                device->setDefaultPixel(transparent);
                m_transactions.emplace_back(transaction.endAndTake());
                // Prime KisTransactionData's first-redo guard, just like commit().
                m_transactions.back()->redo();
            }
        } else {
            for (const auto &transaction : m_transactions) transaction->redo();
        }
    }

    void undo() override
    {
        for (auto it = m_transactions.rbegin(); it != m_transactions.rend(); ++it) (*it)->undo();
    }

private:
    KisNodeList m_layers;
    std::vector<std::unique_ptr<KUndo2Command>> m_transactions;
};

class Controller : public QObject {
public:
    Controller(QMenu *menu, KisViewManager *view) : QObject(menu), m_menu(menu), m_view(view)
    {
        setObjectName(QStringLiteral("skrita_document_tools"));
        initializeRecoveryInterval();
        menu->addSeparator();
        m_layer = menu->addAction(i18n("Clear Layer…"));
        m_layer->setObjectName(QStringLiteral("skrita_clear_layer"));
        m_canvas = menu->addAction(i18n("Clear Canvas…"));
        m_canvas->setObjectName(QStringLiteral("skrita_clear_canvas"));
        m_recovery = menu->addAction(QString());
        m_recovery->setObjectName(QStringLiteral("skrita_recovery_autosave"));
        menu->setToolTipsVisible(true);
        connect(m_layer, &QAction::triggered, this, [this] { clear(false); });
        connect(m_canvas, &QAction::triggered, this, [this] { clear(true); });
        connect(m_recovery, &QAction::triggered, this, [this] { recoverySettings(); });
        connect(menu, &QMenu::aboutToShow, this, [this] { refresh(); });
        refresh();
    }

private:
    QString documentProblem() const
    {
        if (!m_view || !m_view->document() || !m_view->image()) return i18n("Open a document first.");
        if (!m_view->document()->isReadWrite()) return i18n("This document is read-only.");
        if (!KisConfig(true).undoEnabled()) return i18n("Enable Undo in Krita settings before clearing artwork.");
        if (m_view->document()->isSaving() || !m_view->image()->isIdle()) {
            return i18n("Wait for painting, processing or saving to finish.");
        }
        return QString();
    }

    void refresh()
    {
        const int seconds = KisConfig(true).autoSaveInterval();
        m_recovery->setText(seconds > 0 ? i18n("Recovery Autosave: %1 s…", seconds) : i18n("Recovery Autosave: Off…"));
        m_recovery->setEnabled(!preferences().isEntryImmutable("AutoSaveInterval"));
        m_recovery->setToolTip(i18n("Configure native layered KRA recovery copies; this does not replace Save."));
        QString layerProblem = documentProblem();
        QString canvasProblem = layerProblem;
        if (layerProblem.isEmpty()) {
            const KisImageSP image = m_view->image();
            layerProblem = paintLayerProblem(m_view->activeNode());
            // Enable the dialog if ANY explicit background choice is safe.
            // A locked background can be kept; other locked artwork blocks all clearing.
            for (const KisNodeSP &background : backgroundChoices(image)) {
                canvasProblem = canvasPlan(image, background).problem;
                if (canvasProblem.isEmpty()) break;
            }
        }
        m_layer->setEnabled(layerProblem.isEmpty());
        m_layer->setToolTip(layerProblem.isEmpty() ? i18n("Clear all pixels of the active paint layer, with confirmation and Undo.") : layerProblem);
        m_canvas->setEnabled(canvasProblem.isEmpty());
        m_canvas->setToolTip(canvasProblem.isEmpty() ? i18n("Clear artwork on all paint layers, including hidden layers; choose the background to keep.") : canvasProblem);
    }

    void recoverySettings()
    {
        if (preferences().isEntryImmutable("AutoSaveInterval")) return;
        QPointer<Controller> self(this);
        QPointer<QDialog> dialog = new QDialog(m_menu);
        dialog->setObjectName(QStringLiteral("skrita_recovery_settings"));
        dialog->setWindowTitle(i18n("Recovery Autosave"));
        auto *layout = new QVBoxLayout(dialog);
        auto *description = new QLabel(i18n(
            "Native recovery autosave writes a full layered KRA copy, separate from your saved drawing. "
            "The interval applies to open documents and future documents. Use Save or Save As for your own file.\n\n"
            "Busy images and slow or failed disk writes can delay recovery copies; this is not a guaranteed deadline. "
            "A crash can lose changes since the last completed copy. Undo history is not recovered. "
            "Recovery copies are normally removed after a successful save or a clean close; they are not a version history."), dialog);
        description->setWordWrap(true);
        layout->addWidget(description);
        auto *seconds = new QSpinBox(dialog);
        seconds->setObjectName(QStringLiteral("skrita_recovery_interval_seconds"));
        seconds->setAccessibleName(i18n("Recovery autosave interval in seconds"));
        // Native QTimer starts delay * 1000 in a signed int.
        seconds->setRange(0, std::numeric_limits<int>::max() / 1000);
        seconds->setSpecialValueText(i18n("Off — no timed recovery copies"));
        seconds->setSuffix(i18n(" s"));
        seconds->setValue(qBound(0, KisConfig(true).autoSaveInterval(), seconds->maximum()));
        layout->addWidget(new QLabel(i18n("Interval in seconds (0 turns recovery autosave off):"), dialog));
        layout->addWidget(seconds);
        auto *current = new QLabel(i18n("Current native preference: %1 seconds. Documents with autosave explicitly disabled remain disabled.", KisConfig(true).autoSaveInterval()), dialog);
        current->setWordWrap(true);
        layout->addWidget(current);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, dialog);
        buttons->button(QDialogButtonBox::Save)->setText(i18n("Apply interval"));
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
        dialog->resize(520, dialog->sizeHint().height());
        const int result = dialog->exec();
        if (!dialog) return;
        const int value = seconds->value();
        delete dialog.data();
        if (!self) return;
        if (result == QDialog::Accepted && !preferences().isEntryImmutable("AutoSaveInterval")) {
            setRecoveryInterval(value);
        }
        refresh();
    }

    void clear(bool wholeCanvas)
    {
        refresh();
        if (!(wholeCanvas ? m_canvas : m_layer)->isEnabled()) return;
        QPointer<Controller> self(this);
        QPointer<KisDocument> document = m_view->document();
        const KisImageSP image = m_view->image();
        const KisNodeSP active = m_view->activeNode();
        const KisNodeList choices = backgroundChoices(image);
        QPointer<QDialog> dialog = new QDialog(m_menu);
        dialog->setObjectName(wholeCanvas ? QStringLiteral("skrita_clear_canvas_confirmation") : QStringLiteral("skrita_clear_layer_confirmation"));
        dialog->setWindowTitle(wholeCanvas ? i18n("Clear Canvas") : i18n("Clear Layer"));
        auto *layout = new QVBoxLayout(dialog);
        auto *explanation = new QLabel(wholeCanvas ? i18n(
            "Clear artwork on every paint layer, including hidden layers and pixels outside the canvas? "
            "Dimensions, layer structure and the native canvas background color stay unchanged. "
            "You may also keep one background layer below. The selection does not limit this action. "
            "Undo restores the cleared pixels.") : i18n(
            "Clear all artwork from paint layer “%1”, including pixels outside the canvas? "
            "The selection does not limit this action. Other layers, dimensions and the native canvas background stay unchanged. "
            "Undo restores the cleared pixels.", active->name()), dialog);
        explanation->setWordWrap(true);
        layout->addWidget(explanation);
        auto *background = new QComboBox(dialog);
        background->setObjectName(QStringLiteral("skrita_clear_canvas_background"));
        background->setAccessibleName(i18n("Background to preserve"));
        background->addItem(i18n("Keep native canvas background color only"));
        for (int i = 1; i < choices.size(); ++i) {
            background->addItem(i18n("Also keep layer “%1” (row %2)", choices[i]->name(), i));
        }
        background->setVisible(wholeCanvas);
        layout->addWidget(background);
        auto *summary = new QLabel(dialog);
        summary->setWordWrap(true);
        layout->addWidget(summary);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
        auto *confirm = buttons->button(QDialogButtonBox::Ok);
        confirm->setText(wholeCanvas ? i18n("Clear Canvas") : i18n("Clear Layer"));
        confirm->setAutoDefault(false);
        confirm->setDefault(false);
        buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
        layout->addWidget(buttons);
        ClearPlan confirmedPlan;
        auto update = [=, &confirmedPlan] {
            const ClearPlan plan = wholeCanvas ? canvasPlan(image, choices[background->currentIndex()]) : ClearPlan { KisNodeList { active }, paintLayerProblem(active) };
            confirmedPlan = plan;
            confirm->setEnabled(plan.problem.isEmpty());
            summary->setText(plan.problem.isEmpty() ? i18n("This will clear %1 paint layer(s). Cancel keeps all artwork.", plan.layers.size()) : plan.problem);
        };
        connect(background, QOverload<int>::of(&QComboBox::currentIndexChanged), dialog, [update](int) { update(); });
        if (wholeCanvas) {
            // Prefer clearing every layer. If blocked by one background lock,
            // choose the first valid kept layer and show it explicitly.
            for (int i = 0; i < choices.size(); ++i) {
                if (canvasPlan(image, choices[i]).problem.isEmpty()) { background->setCurrentIndex(i); break; }
            }
        }
        update();
        connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
        dialog->resize(520, dialog->sizeHint().height());
        const int result = dialog->exec();
        if (!dialog) return;
        const KisNodeSP kept = choices[background->currentIndex()];
        delete dialog.data();
        if (!self || result != QDialog::Accepted) return;
        // A nested modal loop can change/close a document. Never clear a new tab,
        // a newly active layer, or a different image after confirming an old one.
        if (!document || !m_view || m_view->document() != document.data() || m_view->image().data() != image.data() ||
            (!wholeCanvas && m_view->activeNode() != active) || !documentProblem().isEmpty()) return;
        ClearPlan plan;
        {
            KisImageReadOnlyBarrierLock lock(image, std::try_to_lock);
            if (!lock.owns_lock()) return;
            plan = wholeCanvas ? canvasPlan(image, kept) : ClearPlan { KisNodeList { active }, paintLayerProblem(active) };
            if (!plan.problem.isEmpty() || plan.layers != confirmedPlan.layers) return;
        }
        // No GUI event loop between validation and enqueueing. The applicator
        // serializes mutation and handles dirty state, projection and undo/redo.
        KisProcessingApplicator applicator(image, plan.layers, KisProcessingApplicator::NONE,
                                          KisImageSignalVector(), wholeCanvas ? kundo2_i18n("Clear Canvas") : kundo2_i18n("Clear Layer"));
        applicator.applyCommand(new ClearPixelsCommand(plan.layers), KisStrokeJobData::SEQUENTIAL, KisStrokeJobData::EXCLUSIVE);
        applicator.end();
        refresh();
    }

    QMenu *m_menu;
    QPointer<KisViewManager> m_view;
    QAction *m_layer;
    QAction *m_canvas;
    QAction *m_recovery;
};

} // namespace SkritaDocumentTools

// Called once during shell initialization, after constructing its File menu.
inline void addSkritaDocumentTools(QMenu *fileMenu, KisViewManager *view)
{
    if (!fileMenu || !view || fileMenu->findChild<QObject *>(QStringLiteral("skrita_document_tools"), Qt::FindDirectChildrenOnly)) return;
    new SkritaDocumentTools::Controller(fileMenu, view);
}

#endif // SKRITA_DOCUMENT_TOOLS_H
