# Canvas tools

The compact toolbar includes **Flip View**, **Symmetry**, **Lasso** and
**Transform**. `SkritaWorkspace.cpp` installs them using `addSkritaCanvasTools`
from `plugins/extensions/skrita/CanvasTools.h`.

## Flood Fill

Choose **Fill** beside **Draw**, or press **F** with the default shortcuts. Tap inside a region to fill it with the foreground colour. A selection limits the fill. Undo reverses the fill in one step.

Open the arrow on **Fill** for **Tolerance** and **Sample all layers**. Higher tolerance includes more similar colours. With sampling off, the active layer alone determines boundaries. Turn it on to colour a blank layer under line art while using the visible outlines to contain the fill. Only the active layer receives paint. Choose **Draw** to resume brushing.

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

## Quick Transform

The three adjacent icons follow [Sketchbook desktop Quick Transform](https://help.sketchbook.com/docs/transforms).
Rectangle and Lasso bring up the puck as soon as you finish drawing a pixel
selection. The four arrows open it immediately for the selected area, or for
the active layer if nothing is selected. Hold Lasso to access the additional
selection shapes or Deselect.

| Target | Gesture |
| --- | --- |
| Outer ring | Drag the artwork in any direction |
| Curved arrow | Rotate around the center of the selected content |
| Center squares | Drag up to enlarge or down to shrink proportionally |
| Top wedge | Drag horizontally or vertically to stretch independently |
| Canvas beside the puck | Tap to relocate the control without editing pixels |
| Checkmark or Enter | Apply the transformation and return to drawing |
| Escape | Cancel and return to drawing |

The canvas opts into a custom widget in the matching transform module.
Preview, selection handling and undo use the same free-transform transaction.
The workspace never reparents native tool-option widgets or opens a separate
options window. Build and install both modules as described in [launcher.md](launcher.md).

The real-Krita GUI probe is `devtools/skrita/test-canvas-tools.py`. Prepare its profile without launching:

```sh
python3 devtools/skrita/test-canvas-tools.py --prepare /tmp/skrita-canvas-probe
```

Launch the integrated installed build separately with the environment values
printed by the command (and an outer timeout), then inspect `checks.json` in
that directory. The probe checks a panned fixed-center flip, rotated round trip,
pixel preservation, guide action state, real rectangle and lasso gestures,
puck placement, moving pixels, cancellation, application and undo. It does not replace the pen and
guide persistence acceptance checks below.

Additional acceptance checks

- Flip twice at fit, zoomed/panned and rotated views: the image center stays
  fixed, the view returns to its prior placement, and image pixels/undo history
  do not change. Also check shortcut M and multi-document check states.
- Each symmetry axis and both together: dashed guides, mirrored brush marks,
  draggable unlocked handles, fixed locked guides, hide/show, recenter, and KRA
  save/reopen with states and positions retained.
- Check a rotated and mirrored view, mixed DPI, mouse and stylus input. Verify
  the blue highlight follows each region and that no options panel opens.
- Check a small selection near a palette. Tap another canvas location and
  verify the puck follows without changing the selected pixels.
