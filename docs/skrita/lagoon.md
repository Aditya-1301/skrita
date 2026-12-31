# Skrita corner lagoon — ADI-5

The implementation is confined to `plugins/extensions/skrita/lagoon/`. It is a native child QWidget, created through `registerSkritaLagoon(workspace, viewManager, hooks)` after the workspace controller initializes. No parent sources or build registration were changed by this task.

## Integration

After `kis_add_library(kritaskrita ...)` in the parent module CMakeLists, add:

```cmake
add_subdirectory(lagoon)
```

Include `lagoon/Lagoon.h` in the workspace integration code and call once per window after initialization:

```cpp
SkritaLagoonHooks hooks;
hooks.favourites = [favouritesAction] { favouritesAction->trigger(); };
hooks.layers = [layersAction] { layersAction->trigger(); };
hooks.colour = [colourController] { colourController->openSelector(); };
hooks.brushControls = [puckController] { puckController->toggleBoth(); };
registerSkritaLagoon(this, viewManager(), std::move(hooks));
```

The callback variables/methods above illustrate the contract; bind actual window-local component APIs. Ensure captured targets outlive the lagoon or capture QPointers and check them. The factory returns the widget, or null if registration fails. The workspace owns the child overlay. Empty callbacks visibly disable the corresponding sector. Colour and Brush controls additionally require an active document. The parent must preserve its resource controller's editable-document checks. Undo resolves and triggers the window-local native `edit_undo` QAction only when enabled; no document editing or independent undo stack is introduced.

## Behavior

The closed launcher occupies only its visible 56 × 56 DIP rectangle, 8 DIP from the bottom-left. Press opens immediately and retains UI ownership. Only the open transient expands to the content rectangle, consuming outside dismissal. Six sectors use the specified 40–196 radius, 15-degree boundaries and exact command order; outer labels have full 44-DIP hit rectangles. In compact content below 420 × 340, six 44-high rows replace the fan. The minimum supported 800 × 600 application leaves sufficient space for either presentation. Labels, indicators and keyboard focus are painted with logical coordinates. Unicode monochrome symbols are accompanied by text; glyph appearance depends on the installed font.

A short neutral release pins the fan; maximum excursion, rather than final displacement, determines the 8-DIP threshold. Pinned outside release closes, valid sector release dispatches once, and disabled or neutral release dispatches nothing. Space/Enter opens pinned; arrows traverse enabled sectors; Enter runs one; Escape cancels. Hover cannot open or execute commands. Focus returns to a still-visible prior widget before a command opens its own editor.

Navigate opens four child-panel targets: Pan, Zoom, Rotate, Reset View. Pan uses the native preferred centre and drag delta. Zoom calls native setZoom with start zoom times `2^(-dy/120)`. Rotate applies start rotation plus `dx/2` using the native controller. Default native transformation anchors are canvas centre, with native zoom bounds and pixel-alignment handling. Reset View fires on release within its target and clears rotation then fits the document. Drag release commits view changes; Escape or cancellation restores zoom mode/value, rotation and preferred centre. These view operations do not touch image pixels or the document undo stack.

Workspace cancellation, context switches, document destruction, application/window deactivation, parent resize, screen changes, owned mouse capture loss and widget hiding cancel and dismiss. A cancelled initiating release is consumed through a window-scoped Qt event filter. Mouse sequences use Qt grabMouse and cancel if acquisition fails. Tablet sequences use Qt's press-target routing and a window-scoped filter for owned moves/releases outside the widget; unique device ID identifies the initiating pen and other contacts are consumed during capture. Accepted tablet events suppress synthesized mouse duplicates during the sequence and for 150 ms afterward. Touch UI is intentionally disabled for this component; no global touch recognizer is installed. Parent cancellation must run before switching native canvas context, as required by SkritaWorkspace.h.

## Validation and outstanding gates

`gesture_test.cpp` checks sector interiors and boundaries, neutral/outside positions, pin threshold, zoom ratio and rotation scale. Run:

```sh
c++ -std=c++17 plugins/extensions/skrita/lagoon/gesture_test.cpp -o /tmp/skrita-lagoon-gesture-test
/tmp/skrita-lagoon-gesture-test
```

On 2026-12-31 this command was attempted but the host has no C++ compiler (`c++: command not found`). An isolated syntax check was also attempted using `podman exec skrita-adi21-compile ninja -C /build -t commands ...imagesplit.cpp.o`; Podman reported the container was not running. The container was not restarted and baseline build state was not changed. Consequently neither C++ compilation nor these executable tests is claimed to pass. Source audit verified the native canvas controller/coordinate APIs and workspace signal/registration contract.

Remaining gates: compile/link the component with existing Krita flags, execute the standalone tests, integrate actual callback targets, and run GUI acceptance on X11 and Wayland with a real pen. Specifically verify grabs/cancellation and duplicate suppression, pen secondary-button behavior, simultaneous contacts, cross-overlay strokes, disabled Undo, one dispatch per release, document close during navigation, exact transform rollback (including native pixel alignment), focus/accessibility announcement, launcher placement after workspace restore, 800 × 600 and 100/150/200% mixed-DPI transitions. The painted panel has keyboard fan selection and accessible widget naming, but individual painted sectors are not separate accessibility objects; screen-reader per-sector exposure remains a gap. Physical pen input and compositor behavior cannot be established by a source audit.
