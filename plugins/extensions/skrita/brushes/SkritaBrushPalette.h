// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef SKRITA_BRUSH_PALETTE_H
#define SKRITA_BRUSH_PALETTE_H
class QWidget;
class SkritaWorkspace;
class KisViewManager;
/** Call once, after workspace initialization. Registers overlay and toolbar toggle.
 * Includes the compact favourites strip and a sibling child Brush Library using
 * installed resources. Brush Properties triggers the optional parent action
 * named skrita_open_brush_properties (no properties panel is created here).
 * Returns nullptr if registration fails. Ownership belongs to overlayParent(). */
QWidget *createSkritaBrushPalette(SkritaWorkspace *workspace, KisViewManager *view);
#endif
