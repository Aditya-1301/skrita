# Compact native layers overlay (ADI-3)

Implementation: `plugins/extensions/skrita/layers/SkritaLayers.{h,cpp}`.
This is a child widget, never a docker or separate monitor window. It preserves
all node types through `KisNodeModel`, including nested advanced layers and masks.
Rows show the native thumbnail, name, selection highlight and explicit hidden
label. Advanced restores the captured normal workspace for full layer controls.

## Integration

Include the fragment before `kis_add_library` in the owning plugin CMakeLists:

```cmake
include(layers/CMakeLists.txt)
```

It appends to `kritaskrita_SOURCES` and needs the existing `kritaui` linkage.
After workspace initialization has established its overlay parent and toolbar:

```cpp
#include "layers/SkritaLayers.h"
createSkritaLayers(workspace, viewManager);
```

Call once per workspace/view manager. The factory registers `layers` with
`SkritaWorkspace::registerOverlay`, supplying the toolbar action named
`skrita_toggle_layers`. Registration failure deletes the widget and returns null.
The workspace owns placement/visibility persistence in its isolated settings,
clamping, reset and workspace visibility. Close hides and saves; header drag
saves only on release and Escape restores the starting position. Workspace
cancellation restores an unfinished move before resize/display clamping.

## Native operations and lifetime

Add, duplicate and delete trigger the enabled native actions
`add_new_paint_layer`, `duplicatelayer`, `remove_layer`. Rename uses model EditRole;
visibility uses `trySetNodeProperties`; opacity commits on editingFinished through
`setNodeOpacity`. Raise/lower use the node manager. Internal move drag/drop uses
the native model hierarchy validation and undoable insertion adapter. No node is
flattened or converted. Undo/redo remain the native toolbar/keyboard commands.
Visibility follows native property-command undo policy (including its stateless
property exceptions); there is no replacement undo stack.

Document context changes cancel transient editing/owned drag, detach and destroy
the old model before its adapter, then bind the new document's shape controller.
Actions validate both workspace and view-manager document identity before use.
No retained layer pointer survives document switching. Selection uses the native
selection and activation adapters. The model supplies asynchronous node updates.
Workspace deactivation cancels edits and capture without unbinding the document.

Controls use native Qt widget input and mouse capture; Qt's tablet-to-widget
mouse synthesis is retained rather than processing the same tip twice. Header
capture failure cancels the move. Layer drag remains owned by Qt's internal drag
loop, and workspace cancellation cancels only this tree's active drag. Button
operations retain prior focus; rename and numeric editors retain text focus.
No canvas event forwarding or global touch recognizer is installed.

## Validation evidence and remaining gates

On 2026-12-31, isolated `c++ -fsyntax-only` in container
`skrita-adi21-resume` passed with no diagnostics using the compiler definitions,
include directories and options extracted from
`podman exec skrita-adi21-resume ninja -C /build -t commands` for
`plugins/extensions/imagesplit/imagesplit.cpp`. Only output/source/compile-mode
arguments were replaced. No baseline build files were changed and no full build
or interactive GUI test was performed.

Runtime acceptance remains required: all operations plus undo/redo; document
switch/close during rename, opacity edit and drag; pen synthesized-mouse routing,
release outside, capture loss, Escape, deactivation and mixed-DPI moves on the
target X11/Wayland backend; KRA persistence under ADI-24. In particular Qt drag
cancellation and tablet synthesis are platform behavior, not established by a
syntax check. Native hierarchy validation must be exercised with groups/masks,
locked and advanced layers. The workspace starts with a 232 × 540 palette, switches to 200 DIP wide below 1100 DIP and initially hides it there unless the user has saved a visibility preference. Visual/user review is pending.
