// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
class SkritaWorkspace;
class KisViewManager;
class QWidget;
// Call once after workspace initialization; ownership belongs to overlayParent().
QWidget *registerSkritaBrushPuck(SkritaWorkspace *workspace, KisViewManager *view);
