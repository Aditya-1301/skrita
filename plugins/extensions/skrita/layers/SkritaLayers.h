// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef SKRITA_LAYERS_H
#define SKRITA_LAYERS_H
class QWidget;
class SkritaWorkspace;
class KisViewManager;
// Call after workspace initialization. Ownership belongs to overlayParent().
QWidget *createSkritaLayers(SkritaWorkspace *workspace, KisViewManager *view);
#endif
