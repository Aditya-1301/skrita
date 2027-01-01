// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef SKRITA_WORKSPACE_H
#define SKRITA_WORKSPACE_H

#include <KisActionPlugin.h>
#include <KConfigGroup>
#include <QHash>
#include <QList>
#include <QPointer>
#include <QRect>
#include <QStringList>
#include <QVariant>

class QAction;
class QLabel;
class QMenu;
namespace Skrita { class PanelGrip; }
class SkritaColourPuck;
class QToolBar;
class KisAction;
class KisMainWindow;
class KisDocument;

/** One instance per KisViewManager. No document or canvas ownership. */
class SkritaWorkspace : public KisActionPlugin
{
    Q_OBJECT
public:
    SkritaWorkspace(QObject *parent, const QVariantList &);
    ~SkritaWorkspace() override;

    QWidget *overlayParent() const;
    KisDocument *activeDocument() const;
    bool isActive() const { return m_active; }

    // Register only implemented components. Widgets must be child overlays;
    // their own controllers implement pointer ownership, previews and focus.
    bool registerOverlay(const QString &id, QWidget *widget, const QRect &defaultGeometry,
                         QAction *toggle = nullptr);
    void saveOverlay(const QString &id); // Call after a completed move/visibility change.

public Q_SLOTS:
    void resetLayout();

Q_SIGNALS:
    // Direct connections required: restore previews/release owned captures before return.
    void cancelInteractions();
    void documentContextChanged();
    void workspaceActiveChanged(bool active);
    void layoutReset();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void initialize();
    void enterWorkspace();
    void updateDocument();
    void updateDocumentTitle();
    void queueWorkspaceRefresh();
    void refreshWorkspace();
    void raiseOverlays();
    void checkShortcut();
    void clampOverlays();
    void fitToolbar();
    void placeToolbar();
    void setupWindowMenu(QMenu *menu, SkritaColourPuck *colour);
    void restoreEditors();
    void showOverlays();
    void syncOverlayToggles();
    void exitCanvasOnly();
    QAction *nativeAction(const char *id) const;
    void addNativeAction(const char *id);
    bool saveNormal();
    bool loadNormal();
    void preserveNativeSettings();
    void updateEmptyShell();

    struct Overlay {
        QPointer<QWidget> widget;
        QRect defaults;
        bool visible = true;
        QPointer<QAction> toggle;
    };
    QPointer<KisMainWindow> m_window;
    QPointer<QToolBar> m_menuStrip;
    QPointer<QAction> m_toolbarToggle;
    QHash<QWidget *, QPointer<QAction>> m_panelActions;
    QList<QPointer<QAction>> m_editorActions;
    bool m_changingDocument = false;
    QPointer<QWidget> m_toolbarPanel;
    Skrita::PanelGrip *m_toolbarGrip = nullptr;
    QPointer<QToolBar> m_toolbar;
    QPointer<QLabel> m_title;
    QPointer<QWidget> m_emptyShell;
    KisAction *m_reset = nullptr;
    QHash<QString, Overlay> m_overlays;
    QStringList m_overlayOrder;
    QList<QMetaObject::Connection> m_titleConnections;
    QString m_normalKey;
    KConfigGroup m_nativeConfigGroup;
    QByteArray m_normalState;
    bool m_normalMenu = true;
    bool m_normalStatus = true;
    bool m_showingDocument = false;
    bool m_active = false;
    bool m_initialized = false;
    bool m_settingShortcut = false;
    bool m_refreshQueued = false;
    bool m_changingWorkspace = false;
};
#endif
