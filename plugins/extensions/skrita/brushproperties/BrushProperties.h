// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef SKRITA_BRUSH_PROPERTIES_H
#define SKRITA_BRUSH_PROPERTIES_H
class QWidget;
class SkritaWorkspace;
class KisViewManager;
/** Call once per view manager after the workspace has an overlay parent.
 * Registers skrita_open_brush_properties in the native action collection.
 * The returned, initially hidden child panel belongs to overlayParent().
 */
QWidget *registerSkritaBrushProperties(SkritaWorkspace *workspace, KisViewManager *view);
#endif
