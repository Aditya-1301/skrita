// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef SKRITA_COLOUR_PUCK_H
#define SKRITA_COLOUR_PUCK_H
#include <QObject>
#include <QPointer>
class SkritaWorkspace;
class KisViewManager;
class SkritaColourPuck : public QObject
{
    Q_OBJECT
public:
    static SkritaColourPuck *create(SkritaWorkspace *workspace, KisViewManager *view);
    ~SkritaColourPuck() override;
public Q_SLOTS:
    void openSelector(); // Lagoon Colour command; never toggles a preview closed.
    void cancel();
protected:
    bool eventFilter(QObject *, QEvent *) override;
private:
    SkritaColourPuck(SkritaWorkspace *, KisViewManager *);
    bool commit();
    struct Private;
    Private *d;
};
#endif
