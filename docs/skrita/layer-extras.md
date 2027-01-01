# Layer backgrounds, filters and transparency

`plugins/extensions/skrita/layers/LayerExtras.h` implements feedback 10, 14 and
15 as an inline, parent-owned extension to the layer palette. It adds no moc
target or compilation unit.

## Integration

Include `LayerExtras.h` from the layer palette source. Append the extras once
to both the persistent layer actions menu and each transient layer context
menu, after selecting the node that was right-clicked:

```cpp
addSkritaLayerExtras(menu, view);
```

The helper is idempotent for the lifetime of a menu. Add the background button
below the layer tree:

```cpp
layout->addWidget(createSkritaBackgroundButton(this, view));
```

Both helpers are global inline functions with the requested signatures. Their
widgets and connection receivers belong to the supplied menu or parent. The
button and submenu controls have square corners and compact 36-pixel minimum
heights. The caller continues to own the rest of the palette's appearance.

## Background colour without a layer

The button shows the native image projection background, with a checkerboard
swatch for partial or complete transparency. Click it to choose colour and
alpha. The layer menu also offers **Canvas background → Transparent** and
**White** for single-action changes. Background controls are disabled without
an editable document.

The implementation calls
`KisLayerUtils::changeImageDefaultProjectionColor()`. This schedules Krita's
native undoable processing command, updates the animation background and
refreshes the image projection. It does not add, remove or paint a layer.
Changes retain the projection colour space/profile. The background participates
in the merged image and is saved in KRA's `CANVASPROJECTIONCOLOR`; it is not
merely a canvas display preference. Export formats and export options continue
to determine their support for transparency.

The colour dialog changes nothing until acceptance. Cancel adds no undo
command. Accepting after the view switches to another document, the original
document closes, the image is replaced, or the document becomes read-only does
nothing. The dialog is owned by the main window, so destroying a transient
context menu cannot destroy its colour dialog unexpectedly.

Existing documents keep their existing layers. An old opaque background layer
can cover the projection background; hide that authored layer if the projection
background should be visible. No automatic conversion or deletion occurs.

### Default new documents

Skrita's **New drawing** dialog is used by the empty screen, File → New and
Ctrl+N. It remembers the last width, height and paper colour in the Skrita
profile. The initial settings are 1920 × 1080, 300 dpi, 8-bit RGB and white
paper. Pick a colour with alpha or choose **Use transparent background**.
The dialog calls `KisDocument::newImage()` with `KisConfig::CANVAS_COLOR` and
one unlocked paint layer. It leaves native template and clipboard preferences
untouched. Comic templates are deferred to ADI-42.

## Layer adjustments and masks

**Adjust colour / filters** provides Hue/Saturation, Levels, Colour balance,
Desaturate and Gaussian blur. **All filters** groups the installed native filters
by their existing category. Each entry triggers its existing
`krita_filter_<id>` action, retaining the native preview, selection handling,
Cancel behaviour, colour handling and undo. Filters require an editable layer
with an editable paint device; a selected mask does not enable destructive
layer adjustments.

**Add editable filter mask…** opens the native filter-mask dialog. It keeps the
underlying pixels available for later adjustment. Select an existing filter
mask and use **Edit selected filter mask…** to open its native properties.
Krita's native dialog handles cancellation and undo of mask creation.

**Transparency / masks** provides:

- **Add transparency mask**: creates a native mask under the selected layer.
  A selection initializes the mask through the native action. Paint black on
  the mask to hide pixels and white to reveal them.
- **Move layer alpha into mask**: extracts the selected paint layer's existing
  alpha using the native split-alpha action.
- **Lock transparent pixels**: checked when the selected paint layer's alpha is
  locked; paint remains inside existing pixels.
- **Clip to layers below (inherit alpha)**: checked when the selected layer
  inherits the alpha of lower layers in its group.
- **Create clipping group**: invokes the native quick clipping group action.

All layer mutations use native actions. Each proxy checks document validity,
image membership, node type, editability and native action enabling again when
triggered. Structural and property actions first normalize the native selection
to the compact palette's active node, avoiding an unrelated multi-selection
left in another native layer view. A mask selection cannot cause mask creation
on a different sibling layer. Original action text, shortcuts, checked state
and enabled state are not overwritten by the proxies. Menus refresh their
checked/enabled state when opened, when native actions change and when the
active node or view changes. The background button follows view changes and
native image-modified/colour-space signals, including undo and redo.

## Verification

Run `layers/tests/extras.py` in a disposable PyKrita session with the integrated plugin.
It creates its own document and checks the production background button,
partial alpha, cancellation, undo/redo, KRA round-trip without an extra layer,
the transparent-background menu command, alpha-property undo, mask placement
and undo, filter cancellation and context disabling. It does not build or
launch the application. Run it from an existing isolated PyKrita harness:

```python
import runpy
probe = runpy.run_path('/src/plugins/extensions/skrita/layers/tests/extras.py')
probe['run']('/tmp/skrita-layer-extras-results')
```

Additional pointer checks

1. Open the persistent layer menu, then right-click a different row. Verify
   that both menus expose the extras and only that row is affected.
2. Open Hue/Saturation, adjust its preview, accept, undo and redo. Verify that
   another layer's pixels remain unchanged. Repeat with an active selection
   and a second installed filter.
3. Create and edit a filter mask. Cancel creation once and confirm there is no
   residual mask. Accept another, adjust it later, then undo creation.
4. Test a paint layer, group, filter mask, transparency mask, locked parent,
   hidden layer, read-only document and no document. Unsupported actions must
   be disabled. Undo/redo must refresh the alpha checks.
5. Change the background, switch documents, close the original document and
   exercise repeated context-menu creation/destruction. An obsolete picker
   must never modify another image.
6. Save/reopen partial and zero-alpha backgrounds and export a transparency
   supporting format. Repeat on a non-sRGB or higher-bit-depth document.

The native source already includes a projection-colour KRA round-trip test in
`plugins/impex/libkra/tests/kis_kra_saver_test.cpp`, and the existing layer
interaction/lifecycle probes remain applicable to the surrounding palette.
