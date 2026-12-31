# Skrita desktop interactions — ADI-22

Status: implementation reference for sprint 1, pending user visual review. Target: Linux desktop Krita fork, classic Windows SketchBook-inspired canvas-first workflow. This specifies intended behaviour, not a claim that controls are already implemented.

Issue: https://linear.app/aditya-1301/issue/ADI-22/specify-the-first-sprint-sketchbook-style-layout-and-pen-interactions

[Original annotated layout](layout.svg). All measurements below are Qt device-independent pixels (DIP), relative to the application content area below window decorations. The diagram is an original schematic, not a traced proprietary screenshot.

## Layout and initial state

At 1440 × 900: compact toolbar at top, height 48; favourites floating at x16/y72, width 64; layers floating at right margin 16/y72, width 232; two 64-diameter pucks at x104/y104 and x180/y104; lagoon launcher in the bottom-left 56 × 56 area, inset 8. Keep the centre a neutral canvas surround and white document. Toolbar order: File menu, Undo, Redo, Brush, Eraser, Mirror View, separator, Favourites, Layers, Reset layout. Show document name/dirty indicator without squeezing controls. Use original monochrome icons, subdued grey surfaces and a single accent for selected tools. Titles and tooltips identify every control; selection never relies on colour alone.

First entry shows favourites, layers, both pucks and collapsed lagoon. Default tool is freehand brush; eraser off, opacity 100%, foreground near-black. Do not change an existing document's tool parameters on later workspace switches. Additional capabilities open as local optional panels within Skrita.

Favourites: one column of eight 48 × 48 labelled/tooltip brush tiles, 8 DIP padding; active tile has border and check mark. Click/release selects once; drag on tiles does not paint or reorder in sprint 1. Overflow scrolls. Layers: reuse native layer model, visibility, lock, rename, selection and add/delete operations; 44-high rows; header drag and close button, bottom add/delete controls. Delete uses Krita's existing action and undo semantics. A layer click never starts a stroke. Hidden palettes reopen from toolbar or lagoon at their saved, clamped position. Header drag moves a palette; close only hides it. Reset layout restores prescribed geometry and visibility, preserving document and painting settings. No separate monitor windows.

Palette and puck positions persist per workspace after a completed move. Clamp entire header and each control within the current content rectangle on resize, display changes and restore. Cancel a move before reclamping if the display changes mid-drag. Palettes remain child overlays of this main window, never independent top-level windows.

## Lagoon: press, drag, release

The bottom-left launcher owns only its visible 56 × 56 hit area; no invisible canvas-wide activation zone. Primary mouse button or pen-tip press immediately opens a quarter fan inward (up/right), captures the initiating pointer and consumes the press. No dwell or long-press delay. Hover alone does nothing. Touch follows this rule only when touch UI input is enabled; palm contacts do nothing during a pen interaction.

Fan origin is launcher centre. Radius below 40 is a neutral cancellation zone; radius 40–196 is the selectable ring. Angle is measured counterclockwise from right: six equal 15-degree sectors within 0–90 degrees, in order Favourites, Layers, Colour, Brush controls, Undo, Navigate. Each sector has an icon, text and at least a 44 × 44 target at its outer label; show disabled commands visibly. Angles exactly on a boundary choose the next sector; 90 belongs to Navigate. Outside the quadrant or beyond radius 196 clears highlight. There is no hover execution. Drag updates highlight; release on an enabled sector dispatches exactly one command and closes the fan. Release in neutral/outside/disabled space closes with no change. Brush controls toggles both pucks together; Colour opens the colour selector beside its puck. Undo dispatches the native action once. Redo remains on the toolbar. Navigate opens a child panel with Pan, Zoom, Rotate and Reset View. Drag directly on Pan to move the view by the drag delta, on Zoom vertically to double magnification per 120 DIP upward, or on Rotate horizontally to rotate one degree per 2 DIP rightward. Anchor zoom and rotation at canvas centre. Use native canvas transforms and bounds. Reset View fits the document and clears rotation. Release ends the drag, Escape during a drag restores the starting transform, and tapping outside closes the panel without painting.

Release in the neutral zone without crossing 8 DIP movement instead pins the fan open for accessibility: a subsequent click/release on a sector runs it and closes; outside click is consumed and closes. Keyboard activation of the launcher (Space/Enter) opens this pinned form, arrows traverse enabled sectors, Enter executes, Escape closes. This is the sole intentional exception to release-to-dismiss. The fan does not move the launcher. No command is committed on press.

Escape, pointer cancellation, capture loss, application deactivation, active document destruction or display reconfiguration cancels an active fan with no dispatch. The next release is consumed if it belongs to the cancelled sequence; it never reaches the canvas.

## Brush and colour pucks

Brush puck: primary press snapshots brush size and opacity, captures pointer and shows numeric HUD. Movement below 8 DIP is a click. Once either axis crosses 8 DIP, lock to the larger absolute axis (ties horizontal). Horizontal adjusts size: `size = clamp(startSize * 2^(dx/80), 1, 1000)` in document pixels. Vertical adjusts opacity: `opacity = clamp(startOpacity - dy/2, 0, 100)` percent; 2 DIP upward adds one percentage point. Show axis and units; keep the other value fixed. Values preview through the same resource state as native toolbar controls. Release commits; Escape/cancel/capture loss restores the snapshot. A click opens a compact numeric Size/Opacity popover (spin boxes, Apply/Cancel); Enter applies, Escape reverts. Pressure has no effect on puck adjustments. Document changes cancel before switching resources.

Colour puck: click opens a clamped child popover containing hue ring, saturation/value square, previous/current swatches, recent colours, a transparent paint toggle bound to native eraser mode, a pen-accessible eyedropper, numeric colour entry and Apply/Cancel. Click or press/drag inside hue or SV control previews foreground colour; release ends that adjustment and keeps popover open. Apply/Enter commits all previews; Escape, outside click or deactivation restores the colour from opening. Outside dismissal consumes the click. Numeric colour entry explicitly labels its colour space; convert through Krita's colour management, preserving the document profile. Do not silently treat all document colours as sRGB hex. The eyedropper button activates native sampling for one canvas pick and then restores the previous tool. Ctrl+tip remains available after dismissing the popover; sampling never paints.

Each puck has a small visible move grip with a 44 × 44 hit box beneath it, separate from the adjustment surface. Drag the grip to reposition, release saves, Escape restores its position. Touch uses at least 44 DIP targets. No modifier-dependent puck movement. Brush/colour controls are disabled without an editable document; launcher and workspace recovery remain available.

## Input routing, focus and navigation

One input owner per sequence: choose UI versus canvas on press, retain ownership until release/cancel. An existing canvas stroke cannot enter a puck or lagoon by crossing over it; defer UI activation until its stroke ends. A UI-owned gesture cannot become a stroke by leaving the widget. Accept tablet events and suppress their synthesized mouse duplicates for the same sequence. Track initiating device/pointer ID; ignore other contacts during capture. Handle release outside the widget through Qt's supported capture/event routing; on Wayland capture failure cancel rather than synthesize a canvas release or retain a stale grab. Always clear ownership on destruction/deactivation. Do not forcibly end another input owner's stroke.

Palette buttons do not steal permanent keyboard focus: after an operation return focus to the prior canvas if still valid. Numeric editors, rename fields and menus keep focus while editing. Suppress painting hotkeys while an editor owns text focus; Tab traverses UI controls there. Escape cancels the innermost transient interaction before reaching the canvas. Visible keyboard focus rings and accessible names are required. Keyboard workspace recovery works with canvas, palette or editor focus after cancelling an active edit. Modal dialogs retain their normal modality; recovery runs after dismissal.

Preserve Krita Default canvas navigation: Space+primary drag pan; middle-button drag pan; Shift+Space+primary drag rotate; Ctrl+Space+primary drag zoom; wheel zoom; Ctrl+primary canvas gesture sample foreground; Shift+primary canvas drag adjusts brush size. Right-click/pen secondary retains Krita popup palette. These apply only when a sequence starts on canvas. Two-finger navigation stays native when configured; no new global touch recognizer. No gesture requires pointer movement outside the app window.

## Recovery and shortcuts

Use `skrita_reset_layout` on Ctrl+Shift+F12 and in the compact File menu. Reset restores the positions and visibility of Skrita controls while preserving the document, selection, undo history, brush and colour. It cancels active UI previews and pointer capture. No user-facing action or shortcut switches to the full stock Krita workspace. Internal native layout snapshots may still be used for safe window teardown and configuration isolation. They are implementation bookkeeping. Fresh launch and the empty-document state must provide Skrita New/Open access. The remaining continuity checks are tracked in ADI-26. On restart restore geometry without active captures or popovers.

| Command | Existing action ID | Retained shortcut |
| --- | --- | --- |
| Freehand brush | `KritaShape/KisToolBrush` | B |
| Eraser mode | `erase_action` | E |
| Undo / Redo | `edit_undo` / `edit_redo` | Ctrl+Z / Ctrl+Shift+Z |
| Size smaller / larger | `decrease_brush_size` / `increase_brush_size` | [ / ] |
| Opacity lower / higher | `decrease_opacity` / `increase_opacity` | I / O |
| Mirror view | `mirror_canvas` | M |
| Canvas Only | `view_show_canvas_only` | Tab (canvas focus only) |
| Show dockers | `view_toggledockers` | No upstream default; not workspace recovery |
| Brush editor / presets | `show_brush_editor` / `show_brush_presets` | F5 / F6 |
| New / duplicate / remove layer | `add_new_paint_layer` / `duplicatelayer` / `remove_layer` | Insert / Ctrl+J / Shift+Delete |

Source audit: local checkout `0c67fde321`, `krita/krita.action`, `krita/kritamenu.action`, `plugins/tools/tools.action`, `krita/data/input/kritadefault.profile`, `libs/ui/input/KisPopupWidgetAction.cpp`. Popup is an input action named `Show Popup Widget`, not a fabricated QAction ID. The profile serializes Qt keys in hexadecimal (20 Space, 1000020 Shift, 1000021 Control). Continuous puck changes must use shared brush resource setters rather than repeatedly invoking step actions. Mirror View must not invoke destructive layer mirroring (`mirrorNodeX`).

Conflict check across repository `.action` and `.rc` files found no Ctrl+Shift+F12 binding. F7/F8 are occupied in `plugins/extensions/spensettings/SPenSettings.action`; do not assign them. Tab, Shift+drag, right-click and Space combinations already have native meanings above. Inspect the active user's shortcuts and canvas input profile at runtime before registering the new recovery shortcut; expose conflicts and preserve custom assignments. Source audit cannot guarantee compositor, desktop environment or user-config conflicts. Always keep the menu recovery route.

## DPI and smaller windows

Use Qt logical coordinates and font metrics; devicePixelRatio is for raster allocation only. Ship vector icons; do not multiply widget geometry by DPR twice. At 100%, 150% and 200% scale maintain 44 DIP actionable targets, at least 12 DIP body text, 8 DIP spacing and visible contrast. Canvas transforms never affect overlay dimensions.

At 1024 × 768 logical size, toolbar stays 48 high, favourites becomes a 56-wide scroll strip, layers 200 wide. At widths below 1100 auto-hide layers initially behind its toolbar toggle; below 900 auto-hide favourites too. Explicit user opening still works as an overlay. Keep pucks inside the free content region, away from launcher/fan; allow repositioning. Below 700 logical height, reduce palette height and scroll contents; never shrink targets. Toolbar overflow keeps File, Undo, Brush and Reset Layout visible, moves secondary commands into a labelled More menu. Test minimum supported 800 × 600 logical window. Clamp fan labels inward and shrink unused spacing, not hit targets; if quarter fan cannot fit with 44 DIP targets, use a six-row 44-high child menu anchored above launcher with identical commands and release hit-testing. No command may become unreachable when moving between differently scaled displays.

## Starter favourites and resource boundary

Eight intended roles in this order: graphite pencil, hard ink pen, pressure-sensitive ink pen, opaque round paint, soft airbrush, smudge, broad marker, soft eraser. Default graphite at 8 px / 100%; initial role sizes respectively 8, 6, 10, 24, 80, 32, 32, 40 px. Per-preset changes follow Krita's normal preset state behaviour. Eraser favourite selects an actual erasing preset; E remains temporary mode toggle on the current preset, visibly indicated.

Select installed Krita resources by stable resource identity/checksum with display-name fallback; final concrete preset IDs are an implementation inventory item, not invented names. If a role is absent, show unavailable with a resource-picker replacement route; never download silently. Validate the eight roles against the packaged bundle, record provenance/licence/notices with that inventory, and do not copy proprietary SketchBook brush formulas or icons. Matching drawing feel requires user review with a real pressure-sensitive pen.

## User review and acceptance

- At 1440 × 900 and 1024 × 768, user identifies launcher, pucks, favourites, layers and recovery without instruction; canvas remains visually dominant. Compare the supplied schematic to the user's intended classic Windows SketchBook era.
- Draw with pencil, switch to ink, change size and opacity, choose colour, add/select/hide a layer, undo and return to drawing without accidental marks. Target every required control with a pen without keyboard dependence.
- Pan, zoom, rotate and reset using only the pen. Run each lagoon sector, neutral release, outside release, pinned click, Escape and disabled Undo. Each valid release fires once; cancellations fire zero times. Verify left-edge/window-edge releases.
- Drag both pucks, cancel and verify exact restored values/positions; test colour Apply/Cancel and outside dismissal. Confirm size units are document pixels independent of zoom.
- Cross canvas strokes over overlays; drag overlays out over canvas; alternate pen/mouse, test synthesized mouse events, palm contact, Alt+Tab, capture loss, document close and display change. No orphan grab, stuck stroke or leaked dab is acceptable.
- Test keyboard-only navigation and recovery from canvas, numeric edit, hidden palettes and Canvas Only. Default Skrita controls return with usable geometry; document pixels/undo history are untouched.
- At 100/150/200% scale and mixed-DPI transitions, 800 × 600 minimum, verify readable labels, reachable recovery, non-overlapping controls and scroll/overflow behaviour. Record Linux desktop and X11/Wayland backend.
- Have the user sketch for 10 minutes and rate canvas calmness, pen reach, lagoon predictability and brush feel. Record specific misses before sign-off; a schematic alone does not establish visual fidelity.

Open review items: no user-provided classic Windows SketchBook screenshot/version is available to this design task; exact historical spacing and styling remain unverified. Obtain the reference/version for comparison. Confirm starter resource inventory/licences against the actual shipping bundle, validate Ctrl+Shift+F12 on the user's desktop, and measure capture behaviour on the target tablet/backend. These are explicit review/implementation gates, not completed runtime tests.

## Tablet feedback corrections for brush and layer access

The starter brushes form a favourites strip. A clearly named Brush Library
control opens the full installed preset collection with thumbnails, category/tag
filtering and search. Selecting a preset uses it immediately. Add to favourites
is a separate explicit action and must not be required to try a brush.

Provide a visible Brush Properties control beside Library. Double-clicking a
brush opens its properties. The properties panel stays inside Skrita and has
Basic and Advanced views. Basic exposes size and opacity with labelled sliders,
numeric values and live native-state feedback. Advanced exposes the selected
engine's real editable settings through the native settings model or editor.
Availability depends on the brush engine. Do not present unsupported controls
as operational or imply proprietary SketchBook brush formulas are available.

Layer More and Advanced controls must open local layer settings. Show layer
opacity as a labelled slider with a percentage, and expose supported native
blend/locking/group/merge operations without revealing all stock dockers.
Opening these controls must preserve the simplified workspace and current
document. Full workspace recovery remains a separately named application
command and must not stand in for brush or layer settings.

Reference interaction descriptions:
https://help.sketchbook.com/docs/introduction-to-brush-properties
https://www.sketchbook.com/blog/getting-started-on-mac-and-windows
