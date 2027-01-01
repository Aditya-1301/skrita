# Compact native layers overlay (ADI-29)

Implementation: `plugins/extensions/skrita/layers/SkritaLayers.{h,cpp}`.
The layers palette is a child of the Skrita overlay. Its **Layer actions →
Advanced layer controls** command opens a scrollable child page in that same
palette; **Back to layers** returns to the tree. No layer control calls a
workspace restore/switch action or opens the stock layer docker. The parent
shell owns its internal close/welcome bookkeeping separately.

The interaction reference is the official [Sketchbook desktop Layer Editor](https://www.sketchbook.com/blog/getting-started-on-mac-and-windows),
especially its blend-mode header, opacity slider/value, visibility, layer lock,
groups and transparency lock. Skrita retains Krita's native alpha-inheritance
semantics rather than relabeling it as Sketchbook's clipping mask.

## Controls

The regular page keeps native thumbnails, names, selection, nested groups/masks,
the explicit hidden label and native internal move validation. Rows are 84 pixels
high. Paint layers use a 44-pixel preview from the native 48-pixel thumbnail
cache. Groups instead have a tinted header, bold name, drawn open/closed folder,
visible chevron and child count; they never masquerade as artwork thumbnails.
Click the 48-pixel folder area to fold/unfold, or select its name and press Space.
Folding only hides rows; the group's eye controls artwork visibility. Native
collapsed metadata is updated, restored on binding, and retained through normal
same-document updates.
Each row has eye, padlock, alpha-inheritance, transparency-lock and colour-label
controls. Checked controls have a highlighted square background; unsupported
alpha controls are disabled. The eye has a slash when hidden. Tooltips name the
two different alpha operations without changing Krita's semantics.

Add paint layer, **Delete layer** (a trash can) and duplicate stay in the compact
button row. A labelled **New group** button sits in the header. The actions menu
also provides New empty group, Group selected layers, Ungroup, raise, lower,
rename, visibility, merge and colour labels. Deletion remains enabled for the
last layer: Krita's native safe-removal command creates an empty paint layer in
the same undo operation. One Undo restores the removed final layer and removes
that replacement. Missing documents, read-only documents and locked layers or
parents disable trash with an explanatory tooltip and accessible description.
Deleting a populated group requires a **Delete group and contents** confirmation;
Cancel is the default and Escape action. The dialog suggests Ungroup to preserve
artwork. After the dialog, the document identity and active node are validated
again before removal. Ordinary layer/empty-group removal keeps the native safe
last-layer replacement behavior.

The colour dot opens the native label palette directly; the same choices appear
under Colour label in both menus. Native label indices are stored on the node,
so KRA persistence and the standard docker see the same labels. Label changes
use the document's native command adapter and undo stack. Following desktop
Sketchbook, assigning a group label propagates to its descendant layers/groups
in one undo step. A child's label can then be overridden independently. Reapplying
the group's existing colour also brings differing descendants back to that colour.

Right-clicking a row activates that exact native node before opening its menu.
An already selected row preserves the tree's explicit multi-selection; clicking
an unselected row selects it alone. Empty tree space opens nothing. The menu contains an editable opacity
percentage and slider, checked property actions, rename, reordering, grouping,
duplication, merge, trash and colour labels. Context opacity commits target the
originally clicked node and validate the current document and active selection.
The palette and its embedded controls use square corners.

Opacity is available on both pages: a 44-pixel-high absolute-position slider
with a 24-pixel handle and an editable 0–100 percent field. A tap/drag changes
the displayed percent and commits one native opacity command on release.
Keyboard/wheel slider changes and completed percent edits use the same native
command path. Spin-box arrows are painted explicitly so platform-theme image
assets cannot hide them; an arrow click commits immediately. Undo immediately refreshes both controls. Unchanged percent
fields do not submit a command on focus loss. Escape, capture loss, workspace
cancellation, document switches and active-node changes discard unfinished
slider gestures. Slider drags do not preview canvas opacity before release.

The advanced page supplies:

- The native categorized `KisCompositeOpComboBox`, validated against the current
  composite operation's parent color space. Unsupported modes remain disabled.
- Full-width, 44-pixel **Visible**, **Locked**, **Inherit alpha** and **Lock alpha**
  rows, reflecting only properties exposed by the native selected node.
- **New group**, **Group selected layers**, **Ungroup**, context-named **Merge
  with layer below / Merge group**, **Duplicate layer** and **Delete layer**.

Paint, duplicate and merge buttons follow their native action's enabled state,
with additional merge checks. Group creation/ungroup validate the document and
native node graph directly, avoiding the hidden stock docker's action gates. Trash validates the native
node directly and uses `KisNodeManager::removeSingleNode`: the `remove_layer`
action is owned by the stock layer docker and can retain a disabled or detached
canvas gate when that docker is hidden. Locked nodes disable opacity,
blend mode and alpha edits while remaining unlockable and visibility-toggleable.
Ordinary masks disable opacity/blend mode; native colorize-mask support is
preserved. Pass-through groups disable blend selection. Missing alpha properties
stay disabled. Merge below requires an editable layer below; group merge is
explicitly named and its tooltip explains native group rasterization.

Opening Advanced never converts, flattens or replaces a layer. Grouping,
reordering, duplication and properties preserve native node types. Only an
explicit merge requests native merge behavior. There is no Flatten All command.
The editor supports Shift ranges and Ctrl selection. **Group selected layers**
uses only this tree's selected editable sibling layers/groups, preserves their
stacking order, and adds an actual native `KisGroupLayer`. Cross-parent selections
and masks are ineligible for this command. Ordinary property edits, duplicate,
merge and deletion target the displayed active node; another docker's prior
multi-selection is never used implicitly.

### Desktop group interactions

The reference is the desktop section and illustrated expanded group in
[Sketchbook's official grouping guide](https://help.sketchbook.com/docs/grouping-layers),
plus its [reordering guide](https://help.sketchbook.com/docs/reordering-layers).
The mobile drill-in group editor is not used.

- **New group** creates an empty native group, with Pass Through enabled. New
  groups insert inside an open editable folder, above a folded folder, or above
  the selected layer according to native insertion rules. **Group selected
  layers** wraps the selected siblings in a new Pass Through folder. Each action
  is one document undo step; the native node identities survive redo.
- Drag the dotted handle at a row's upper right. A handle press retains an
  existing multi-selection. Native drop targets are initialized from the drag's
  MIME payload (`KisNodeModel::DropEnabled`), as in the stock layer docker. The
  blue indicator marks insertion; drop onto a folder to move inside, including
  folded folders, which open on drop. Drop between child rows to reorder within
  the group; drop on an unindented/root boundary to move out. Mask moves are not
  offered by these layer/group handles. Each drop and each explicit menu move
  ends its own operation so a second move does not merge into the first Undo step.
- Both menus provide **Move into group**, listing nested folders by path, and
  **Move out of group**. Moving the final child out preserves its empty source
  folder. Read-only documents, locked sources/parents/destinations, incompatible
  child types, cross-document targets and ancestor cycles are rejected. Moving
  a group into itself or its descendants is disabled.
- The folder eye hides/shows the entire group using native container visibility,
  preserving each child's individual visibility. Rename, opacity, lock, duplicate,
  colour label, explicit merge and delete operate on the native group. **Pass
  Through** in the menus switches between pass-through and isolated blending;
  disable it to select a blend mode in Advanced.
- **Ungroup** applies only to a selected folder: it moves all children out in
  stacking order, then removes that empty folder, in one native undo operation.
  It refuses incompatible/locked children instead of losing them. Moving one
  child out uses the separate command and never implicitly deletes its parent.
  Ungrouping an empty group uses the native safe-removal path, including the
  last-layer replacement safeguard.

Group/ungroup batches use `KisProcessingApplicator` with native layer add, move
and remove commands on the document undo stack. Paired native
`KeepNodesSelectedCommand` commands restore active/selected nodes across undo/redo;
the tree mirrors native selection notifications. The remove command for Ungroup
is constructed during redo only after the children have moved: its constructor
snapshots a subtree, so constructing it earlier could delete moved artwork.
An unexpected nonempty group is never removed by this command.

The advanced page has its own scroll area, light palette and native blend-popup
palette. It does not force horizontal scrolling at the shell's 240/260-pixel
responsive widths. The default geometry is 260 × 540 logical pixels. The shell
continues to clamp placement/size to the available drawing area. Saved geometry
and visibility continue to be owned by the parent shell.

## Integration and native commands

Include `layers/CMakeLists.txt` before `kis_add_library` in the owning plugin.
It appends the layer source to `kritaskrita_SOURCES` and uses `kritaui` linkage.
After the overlay parent exists, call:

```cpp
#include "layers/SkritaLayers.h"
createSkritaLayers(workspace, viewManager);
```

Call once per workspace/view manager. The factory registers `layers` and the
`skrita_toggle_layers` component action. Registration failure deletes the widget.
Close hides/saves the palette; header dragging saves only on release, and Escape
restores its starting position.

Opacity and blend mode use `KisNodeManager::setNodeOpacity` and
`setNodeCompositeOp`. The four property rows use `trySetNodeProperties`, preserving
the native property-command undo policy. Paint/merge/duplicate actions are
`add_new_paint_layer`, `merge_layer` and `duplicatelayer`; group creation and
Ungroup use the native image-command batches described above. Context moves use
`KisNodeManager::moveNodesDirect`; deletion uses `removeSingleNode` rather than
the docker-owned `remove_layer` action. Rename and internal drops use
the native node model. Undo/redo use Krita's existing stack.

Document changes cancel editing/capture, detach the old model, destroy it before
its selection adapter and bind the new document's shape controller. Repeated
activation/context notifications for the same document and image keep the
existing model, selection and expanded groups. Every command
validates both workspace and view-manager document identity. The transient drag
node is cleared on release/cancellation; opacity signal observation uses a weak
pointer and is disconnected when the selected node changes. Native model signals
refresh properties and enabled state; opacity also follows `opacityChanged` to
avoid delayed undo refresh. No canvas event forwarding or global recognizer is
installed. Qt tablet-to-widget mouse synthesis remains the pen-input path.

## Latency diagnosis and feedback integration

The old delegate requested `BeginThumbnailRole + 48` while `KisNodeModel`'s
thumbnail cache defaulted to 32. Reading the native implementation shows that
mismatched sizes call `createPreferredThumbnail` synchronously on the GUI
thread, including during repaints and layout. The new binding explicitly calls
`setPreferredThumnalSize(48)` before installing the idle-task manager. The
checkerboard/scaled preview is cached by QImage cache key with a bounded cache;
size hints and nonpaint operations do not request thumbnails.

Action changes and active-row model changes queue one control refresh per event
loop. Changes to other rows do not rebuild the active controls. Blend-list
validation runs only on the advanced page and when the composite operation's
colour space changes; selecting an unchanged blend operation is also skipped.
The model survives same-document reactivation. Native synchronized-event
delivery and node-juggler undo/compression are preserved; this change does not
force delivery, wait for image completion on the GUI thread, or shorten native
timers. Profiling also identified the hidden Brush Properties panel rebuilding the
native preset editor on node changes. It now creates the editor when opened and
refreshes an existing visible editor on node changes. Compare click to tree row
count change on the same document using continuations in the main event loop.

`LayerExtras.h` supplies the sibling implementation's adjustments, filters,
masks and canvas background. The palette calls global
`addSkritaLayerExtras(menu, view)` for its persistent actions menu and each
row context menu, and places `createSkritaBackgroundButton(this, view)` below
the tree/page stack. The header needs to be present before the integrated build;
it adds no separate moc/CMake source requirement.

Reference behavior: official Sketchbook desktop [layer menu](https://help.sketchbook.com/docs/intro-to-layer-menu),
[deletion](https://help.sketchbook.com/docs/deleting-layers),
[grouping](https://help.sketchbook.com/docs/grouping-layers), and
[colour labels](https://help.sketchbook.com/docs/visually-organizing-layers).

## Isolated Qt5 and Xvfb verification

The saved checks live under `plugins/extensions/skrita/layers/tests/`:

- `compile_runtime.py` regenerates and builds the current `/src` plugin graph
  with the canonical container build helper, including Brush Properties and its
  metaobjects. It then recompiles only the staged Layers source to add a
  test-only export reading `SkritaWorkspace::isActive()`. The export is never
  added to product source. `SKRITA_JOBS` defaults to 2; `--layers-only` reuses an
  already rebuilt current plugin graph.
- `run_runtime.py` creates its own profile and Xvfb display, launches the real
  application and requires a passing JSON report and normal exit. Teardown runs
  in a separate callback after native synchronized events have drained, then
  clears/closes only the disposable documents and closes the native windows.
- `feedback.py`, called by `interaction.py`, adds pointer checks for labelled
  group creation; trash with the docker action disabled; eye/lock/alpha controls;
  native colour labels and undo; right-click selection/opacity; visible opacity
  arrow stepping; native model retention; final-layer replacement and undo.
- `interaction.py` drives the real widgets with Qt pointer/keyboard events and
  checks document state and native undo, plus the actual workspace flag, native
  dock visibility, menubar visibility and compact toolbar ownership.
- `run_lifecycle.py` / `lifecycle.py` verify the first single-Background drawing,
  complete close, KRA reopen and a normal KRA file-argument launch. They run both
  first-paint and delayed startup callbacks with separate private profiles. Each
  document transition returns to the outer event loop before bounded readiness
  polling. Assertions read the actual `KisNodeModel`, its rows/current index,
  opacity controls, native node types and pixel hashes, without setting or
  reading `Document.activeNode()` to force native synchronization.

Run only inside a fresh container from `localhost/skrita-sprint1-ready`, with
network disabled and `/src` mounted read-only. Do not mount host profiles,
artwork, display sockets or session buses. From the checkout:

```sh
podman run -d --name skrita-layers-check --network none --security-opt label=disable -v "$PWD:/src:ro" --entrypoint /bin/bash localhost/skrita-sprint1-ready -c 'sleep infinity'
podman exec skrita-layers-check cp -a /src/plugins/extensions/skrita /tmp/layers-plugin
podman exec -w /build -e SKRITA_JOBS=2 skrita-layers-check python3 /tmp/layers-plugin/layers/tests/compile_runtime.py
podman exec skrita-layers-check python3 /tmp/layers-plugin/layers/tests/run_lifecycle.py
podman exec skrita-layers-check python3 /tmp/layers-plugin/layers/tests/run_runtime.py
```

The build helper refuses to instrument source outside a disposable `/tmp`
plugin copy in a container; both launchers also require a container. All build
and runtime writes go to that disposable container. Reports and captures live
under `/layers-result`; no existing application, profile, artwork or host
display is used or restarted.

### Native synchronization and the apparent empty-model regression

A synchronous Python test can show zero model rows, no active selection and
disabled 0% opacity indefinitely even when the model is bound to the correct
document. `KisApplication::notify()` deliberately postpones
`KisSynchronizedConnection` events while event handling is recursive, then
delivers them when the outer handler returns. The shape controller's dummy
graph and native node activation use these events. `QApplication.processEvents()`
and `QTest.qWait()` inside one callback keep that outer handler on the stack;
waiting longer there does not make the layer context ready.

`Document.activeNode()` and `Document.setActiveNode()` both call
`forceDeliverAllSynchronizedEvents()`. The earlier multi-layer interaction
fixture explicitly selected Ink, so it did not exercise this timing. Lifecycle
tests must instead schedule a continuation and return from the current callback
after adding/reopening a view. A polling loop nested inside the same callback,
or a timer invoked by that nested loop, still holds the native barrier.

The supplied failing binary reproduced zero rows/disabled 0% after a nested
1.8-second wait, then displayed its native Background row selected at enabled
100% as soon as the callback returned to a genuine outer-loop continuation.
This diagnosis does not require a product-side timer, a forced synchronization
flush, a replacement model, or edits to native document/selection state.

The runtime results below are historical, from before the feedback changes.

On 2026-12-31, the real Qt5 compile/link and all 64 Xvfb interaction checks
passed in `skrita-layers-sprint1`, including the parent's updated Skrita-only
shell. Verified: opening Advanced preserves `m_active == true`, no native dock
panels/menubar appear, percent and slider opacity changes undo, percent/slider
refresh after undo, one undo restores a whole drag, Escape/selection change
cancel a drag, native Multiply selection/undo, lock/visibility changes,
mask/alpha applicability, pass-through blend disablement, native node-type
preservation, alpha-property changes/undo, duplicate/undo, new group/undo,
group/ungroup/undo, merge below/undo, explicit group rasterization/undo (restoring
the original group and its mask-bearing layer), delete/undo and actual visible
control regions after structural undo. The application exited normally. Local
review artifacts are `/tmp/skrita-layers-result.json`,
`/tmp/skrita-layers-advanced-initial.png` and `/tmp/skrita-layers-advanced.png`.

The empty-model regression recheck used two fresh containers,
`skrita-layers-regression` and `skrita-layers-validation`, with `--network none`,
only the checkout mounted at `/src:ro`, and Xvfb created inside each container.
The current shell, brush library and Brush Properties sources matched the
shared checkout. The current CMake/autogen build passed with `SKRITA_JOBS=2`;
all 66 lifecycle checks and all 64 interaction checks passed with normal exit 0.
The lifecycle checks include exact single-Background rows/current selection,
enabled 100% opacity, model detachment at close, native paint-layer type, pixel
hashes and clean-state preservation after KRA reopen and file-argument launch.
Read-only native inspection confirmed that the model used the correct document
shape controller even during the nested-callback stall: its dummy graph changed
from zero dummies to root plus Background after returning to the outer loop.
No product Layers source change was needed for this failure. Local evidence is
under `/tmp/skrita-layers-investigation/`, including `native-context.json`,
`baseline-nested.json`, `lifecycle-current/summary.json`, `interaction.json`,
the build log, application logs and captures.

Remaining hardware gates: physical stylus synthesis, touch scrolling, release
outside/capture loss on the target X11/Wayland backend, mixed-DPI movement and
small-screen visual review. The runtime fixture is RGBA/U8 with paint layers,
groups and a transparency mask. The separate lifecycle fixture adds single-layer KRA
round-trip and file-argument coverage; other color spaces/node families remain
unexercised. The native blend selector provides its existing
categorized list; the compact page does not expose editing the contents of
filter/vector/mask nodes. Pass-through toggling and multi-selection were added
by the desktop-group work described above; the historical results do not verify
those additions.
These nodes remain native and are never automatically converted.


## Independent production-build group probe

`plugins/extensions/skrita/layers/tests/groups.py` exports `run()` and needs no
instrumented library, ctypes, build helper or container launcher. Execute it from
a disposable PyKrita callback in an already running **current production build**,
preferably with a fresh private profile and no artwork open:

```python
import sys
sys.path.insert(0, "/absolute/path/to/skrita/plugins/extensions/skrita/layers/tests")
import groups
groups.run("/tmp/skrita-groups-probe")
```

`run()` returns immediately. Do not wrap it in `qWait`, `processEvents`, an
in-callback polling loop, or immediate application teardown. Continuations use
`QTimer.singleShot` and return to Krita's outer event loop, including after the
disposable view is added. Read `/tmp/skrita-groups-probe/result.json` once it
appears, or supply `finished=lambda result: ...` to receive completion. The probe
closes only its own disposable document, restores the prior document/workspace
when possible, and leaves application shutdown to its caller. It never opens or
saves artwork or directly writes profile files. Use a private profile because
normal workspace actions may persist application UI preferences.

Checks cover native empty/pass-through group creation, creation undo/redo,
Shift grouping/order/identity/pixel preservation, pointer/keyboard folding,
group visibility and undo, real row-context move alternatives, native drag
enter/move/drop delivery under a real `QDrag`, folded-folder insertion and
root-boundary removal, move undo, self/locked-target rejection, group colour
propagation/undo, Pass Through/undo, ungroup/undo/redo and preservation of child
pixels, populated-group deletion cancellation/default button, and explicit delete
plus native undo. Folded/expanded palette captures accompany the JSON report.
The drag test starts the actual dotted-handle drag and sends Qt drop events to
the production view with its native MIME payload and active drag source;
physical mouse/stylus/backend event delivery
remains a manual gate.

The Linux production plugin passed all 89 group checks on a virtual X11
display. The probe supplies Qt pointer and drag events. Physical stylus
delivery and the compositor still need a tablet session.
