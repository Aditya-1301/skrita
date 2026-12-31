# Canvas tools — feedback 7, 8, 9

The compact toolbar includes **Flip View**, **Symmetry**, **Lasso** and
**Transform**. `SkritaWorkspace.cpp` installs them using `addSkritaCanvasTools`
from `plugins/extensions/skrita/CanvasTools.h`.

## Flip View

The labeled, checkable Flip View button triggers Krita's existing
`mirror_canvas_around_canvas` action. This uses the image center as a document
still point: the canvas center remains at its current screen position, with
the existing zoom level retained. It does not recenter the canvas in
the viewport, mirror around the pointer, or edit pixels. On rotated canvases
Krita's native view reflection can change the canvas orientation; its center
remains the fixed point. The check follows controller mirror notifications,
including keyboard M and switching documents, rather than relying solely on
signals from actions that Krita intentionally blocks during state updates.

The existing M shortcut retains Krita's native default pivot behavior. This
helper changes the toolbar button only and does not overwrite user shortcuts.

## Drawing symmetry

The separate Symmetry menu enables vertical and horizontal guides independently,
including both at once. Its button is highlighted when either is active, and
its tooltip/accessibility name explicitly reports on/off. These are drawing
symmetry controls, separate from the preview-only Flip View button.

The implementation uses Krita's `hmirror_action` and `vmirror_action`, its
`mirrorX-*`/`mirrorY-*` guide actions, and the existing `KisMirrorAxis` decoration.
The native decoration draws dashed lines, supplies pen/mouse/touch movement
handles, and stores positions, visibility and locks in the KRA document.
Drag a visible round handle to move an unlocked guide. Each axis submenu offers
Lock guide position, Show dashed guide, and Center guide on canvas; these act
on the guides and do not pan the canvas. Locks hide the corresponding movement
handle. Hiding a guide leaves drawing symmetry enabled. The main menu has an
explicit Turn off drawing symmetry command.

Labels name the visible guide direction to avoid Krita's potentially confusing
internal convention: `hmirror_action`/`mirrorX` mirrors left/right across a
**vertical** line; `vmirror_action`/`mirrorY` mirrors above/below across a
**horizontal** line. Check marks and native document settings remain synchronized.

SketchBook desktop reference: [Sketchbook symmetry documentation](https://help.sketchbook.com/docs/symmetry)
and [Autodesk's desktop symmetry tools](https://help.autodesk.com/cloudhelp/ENU/SKETPRO-Help/files/sb-tools/SKETPRO_Help_sb_tools_how_to_use_symmetry_tools_html.html).
Desktop SketchBook exposes independent axes, movable center handles, guide
lock/show controls, and recentering. This implementation follows that interaction
using Krita's native guide mechanics. Radial/free symmetry, rotated symmetry
axes, stop-strokes-at-center and double-tap-to-center are not added; centering
is an explicit menu command.

## Lasso and Transform

The labeled split buttons activate real Krita tools and open a local, nonmodal
options panel. Their check states follow the active native tool, including tool
changes made elsewhere. The panel stays available while drawing or dragging
transform handles on the canvas. Selecting an already active Transform does
not restart or commit its in-progress transformation.

The Lasso menu provides freehand, polygon, rectangle and ellipse selection tools;
each opens its actual selection options (replace/add/subtract/intersect, pixel
or vector mode where supported, antialiasing and edge adjustments). It also
exposes native Deselect, Reselect, Select All, Invert, Show Selection, Cut, Copy,
Paste, and Copy/Cut Selection to New Layer. Native enabled and checked states
are retained, so commands requiring a selection become unavailable naturally.

The Transform menu provides the native transform and move tools, their actual
options, and Deselect. Transform's native options include mode, position, scale,
rotation, flip, interpolation and apply/reset controls as supported by Krita.
With a selection it transforms the selected area; without one it targets the
current layer according to the native tool's settings.

The options panel temporarily borrows `KoToolBase::optionWidgets()` and restores
their original layout positions using placeholders when closed. No copies or
secondary tool instances are created, and native value/signal bindings remain
intact. Closing the panel, hiding the Skrita toolbar, switching tools/documents,
or destroying the controls releases the widgets. If a native host has already
reclaimed or destroyed one, it is left with that host. The stock Tool Options
docker and stock toolbars remain hidden; exiting Skrita can reuse their options.

## Size and integration checks

The group is 360 × 44 logical pixels. Narrow windows use a 312-pixel group, a thumbnail for the current preset, and shorter toolbar labels. Menus hold secondary commands. Own buttons, menus
and panel controls use square corners; enabled tools and symmetry have visible
checked states. The panel is bounded to the anchor screen's available geometry
and scrolls its native options instead of expanding the toolbar. The parent
toolbar must provide enough space for its other controls or its usual overflow.

The real-Krita GUI probe is `devtools/skrita/test-canvas-tools.py`. Prepare its profile without launching:

```sh
python3 devtools/skrita/test-canvas-tools.py --prepare /tmp/skrita-canvas-probe
```

Launch the integrated installed build separately with the environment values
printed by the command (and an outer timeout), then inspect `checks.json` in
that directory. The probe checks a panned fixed-center flip, rotated round trip,
pixel preservation, guide action state, the identity/restoration of actual
native option widgets, and Deselect/Reselect. It does not replace the pen and
guide persistence acceptance checks below.

Additional acceptance checks

- Flip twice at fit, zoomed/panned and rotated views: the image center stays
  fixed, the view returns to its prior placement, and image pixels/undo history
  do not change. Also check shortcut M and multi-document check states.
- Each symmetry axis and both together: dashed guides, mirrored brush marks,
  draggable unlocked handles, fixed locked guides, hide/show, recenter, and KRA
  save/reopen with states and positions retained.
- Lasso creation and replace/add/subtract/intersect; Deselect/Reselect/Invert;
  transform selected content and an entire layer; native Apply/Reset/Cancel.
- Reopen options after close and tool/view switches; exit/reenter Skrita;
  ensure stock options still work and no native option widgets are deleted.
- 800x600 and mixed DPI, keyboard access, long translations, narrow toolbar
  overflow, touch and pen interactions. These are runtime acceptance gates,
  not claims established by source inspection.
