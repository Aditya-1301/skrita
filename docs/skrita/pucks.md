# Lagoon and circular pucks

This document describes the current implementation in `lagoon/`, `colourpuck/`, and `brushpuck/`; it supersedes the earlier interaction details in `lagoon.md`, `colour-puck.md`, and `brush-puck.md`.

## Corner lagoon

At rest the lagoon occupies a 72 × 72 logical-pixel widget in the bottom-left corner. Only its 52-pixel circular hub is painted and hit-testable. The previous outer ring is absent, leaving neighbouring palettes and canvas clicks available. Saved geometry from the older 232-pixel launcher is corrected when shown or restored.

Mouse hover or a zero-pressure pen approach over the hub opens the command fan without taking keyboard focus or capturing a drawing sequence. Tap/press opens or pins it. A 180 ms leave delay allows travel between targets; leaving the controls or pen proximity closes the fan when no gesture is held. A gesture already pressed stays owned until release/cancellation. Keyboard Space/Enter opens it, arrows select enabled commands, Enter runs one, Escape cancels, and moving focus away closes it. Keyboard-open menus stay open while keyboard focus remains there.

Only the visible hub, fan/command rectangles, and their short connecting route receive input when expanded. Outside presses dismiss and continue to the original widget. Commands have square rectangular targets with labels; check marks identify visible Brush palette, Layers, Colour selector and Brush controls. The circular hub remains visible while expanded. Native navigation/undo callbacks and their rollback behavior remain unchanged.

## Puck feedback

Both pucks stay circular, and their rectangular corners pass input through to the underlying widget. The size puck permanently shows **Size**, the native size in document pixels, and **Opacity** with its percentage. Press the face (including the labels). Drag up for more brush opacity or down for less, or left/right for size. After eight logical pixels the dominant direction locks and turns blue until release. Every two vertical pixels change opacity by one percentage point. This affects subsequent strokes and leaves the layer opacity alone. Tap for numeric entry. Drag the small bottom bar to move the puck. Its blue rim indicates an active numeric editor. Open the arrow on **Size + Colour** (or **Pucks** on a narrow window) to show either puck independently. The main button is highlighted when both are visible. Press it to hide both or to restore both if either is hidden. Visibility is saved separately for each puck.

On the canvas, **S** switches between the last two brush presets. The existing previous-preset shortcut remains available.

Drag the colour puck left to reduce saturation or right to increase it. Drag up to lighten or down to darken. The first eight pixels distinguish a drag from a tap. Escape cancels a drag. Use the small bottom grip to reposition the puck. Tap the face to open a hue ring and saturation/lightness diamond. The top is white, the bottom black, the left edge grey and the right edge fully saturated.

The colour puck permanently identifies **Colour**, or **Eraser** while the native eraser resource is enabled. The sampled foreground fills its centre, and an open selection transaction has a checked blue rim. Tooltips/accessibility text explain purpose, opening, moving and state. The selector has a Foreground colour heading and an explicit **Eraser mode (transparent paint)** checkbox. The numeric brush and colour panels remain rectangular. Zooming or changing brush resources leaves an in-progress hex entry intact until you apply a colour or cancel.

## Foreground and brush-stroke routing

Selection is routed to the existing window-local Krita resources:

1. Hue ring, HSL diamond, hex, previous and recent colour choices create/retain `KoColor` values and call `KisCanvasResourceProvider::setFGColor`.
2. `libs/ui/kis_canvas_resource_provider.cpp` writes `KoCanvasResource::ForegroundColor` to the canvas resource manager and emits `sigFGColorChanged`.
3. `libs/ui/tool/kis_resources_snapshot.cpp` reads that same `ForegroundColor` resource into `currentFgColor` when the native painting stroke takes its resource snapshot.

Two previous behaviors made selection appear broken. The hue ring retained zero saturation/value when starting from black, leaving the brush black. It now makes an achromatic hue visible (positive saturation, positive brightness), while preserving existing nonzero saturation/brightness for coloured selections. Also, the first press outside the selector previously restored the original foreground and consumed the drawing press. Now a valid outside press commits pending numeric input and the selected native foreground **before** letting the original press reach the native canvas tool. Apply and clicking the colour puck again use the same commit path. Invalid hex keeps the editor open and consumes the rejected press/release.

Choosing a colour turns native eraser mode off so subsequent strokes paint that colour. The user can explicitly re-enable erasing with the labelled checkbox; committing unchanged numeric text preserves that choice. Explicit Cancel/Escape and workspace/display/document cancellation restore the exact opening `KoColor` and eraser snapshot. Foreground choices continue to use the renderer's painting colour space and display conversions, as before.

Tablet hue/diamond and move sequences record the initiating device ID. Secondary-button presses do not start selection or movement, and other contacts do not update an owned sequence. Accepted tablet UI input suppresses its synthesized mouse duplicate for 250 ms. This suppression starts only for owned puck controls, so normal tablet-to-button synthesis elsewhere remains available. Mouse gestures use an explicit grab; pen gestures use Qt tablet press routing plus a window-local filter for an owned sequence. Cancellation clears an in-progress colour-face press and consumes its matching tail, preventing a delayed release from reopening the picker. Filters are scoped to the owning application window.

## Integration and validation

The existing `registerSkritaLagoon`, `registerSkritaBrushPuck`, and `SkritaColourPuck::openSelector` APIs and hooks are unchanged. No shell edits are needed for the hub or foreground routing. The shell toolbar agent owns toolbar labels/indicators; the puck action name is still `skrita_toggle_brush_puck`. The colour selector object name is `skrita_colour_selector`, used by the lagoon's checked indicator.

Standalone checks

```sh
c++ -std=c++17 plugins/extensions/skrita/lagoon/gesture_test.cpp -o /tmp/skrita-lagoon-test
/tmp/skrita-lagoon-test
c++ -std=c++17 plugins/extensions/skrita/colourpuck/interaction_test.cpp -o /tmp/skrita-colour-test
/tmp/skrita-colour-test
```

The lagoon test covers hub exclusion of the old resting arc, sector boundaries, pin distance and navigation math. The colour test covers hue selection from black, white, grey, coloured and zero-brightness saturated colours.

Pointer and tablet acceptance checks

- Restore an old saved lagoon layout; verify only the hub remains at rest and palette/canvas clicks outside it reach their targets.
- Open by hover, pen hover, tap and keyboard; cross the targets, leave, cancel while held, and verify one dispatch with no accidental painting or delayed tail action.
- Start with black; select green on the hue ring; immediately draw without Apply. Check the foreground indicator and actual painted pixels are green on the **first** stroke. Repeat with typed `#00ff00`, Apply, pen input, previous/recent colours and a non-sRGB document.
- Select a colour while erasing: the puck should identify Colour and strokes should paint. Explicitly enable Eraser mode and commit unchanged input: the puck should identify Eraser and strokes should erase. Escape should restore the original native colour and eraser state.
- Verify tooltips, labels, size/opacity feedback, checked rims and toolbar visibility state, including keyboard open/close, layout restore, document switch, cancellation and deactivation.
- Test real stylus secondary buttons, pointer identity, synthesize-mouse behavior, X11/Wayland capture, 800 × 600 and mixed DPI.

Existing limitations remain: HSV controls do not provide keyboard channel sliders, painted lagoon commands do not expose separate accessibility objects, and the native one-shot sampler retains the user's foreground/background destination and other sampler configuration. Source inspection cannot establish compositor-specific capture or physical-pen behavior.
