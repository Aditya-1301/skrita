# Skrita document tools

The File menu includes **Recovery Autosave**, **Clear Layer** and **Clear Canvas**.
`SkritaWorkspace.cpp` installs these actions through `addSkritaDocumentTools`.
The menu owns the actions and connections, with a guarded pointer to its view.
A timed recovery test changed the interval from 30 to 5 seconds, added a
transparency mask, and verified that the native KRA recovery archive contained
both the paint layer and the mask. The original saved drawing was byte-identical.
Clear Canvas and Undo also restored the original stroke pixels byte for byte.

## Native recovery autosave

- The existing native `AutoSaveInterval` preference, including inherited values
  and an explicitly disabled interval, takes precedence. Only an absent,
  writable preference is initialized to **30 seconds**. Opening a second shell
  does not reset it. A managed immutable setting cannot be changed here.
- **Recovery Autosave: …** opens a dialog with an interval explicitly in
  **seconds**; `0` disables timed recovery copies. Apply persists through
  `KisConfig::setAutoSaveInterval`. Cancel changes nothing.
- `KisConfigNotifier::notifyConfigChanged()` immediately reaches existing
  documents' native `slotConfigChanged()` and reloads their cached interval.
  Future documents read the same native preference at construction. Per-document
  `setAutoSaveActive(false)` is respected; this component never enables it.
- Values offered by the editor cannot exceed `INT_MAX / 1000` seconds, avoiding
  overflow in the native millisecond timer. An existing out-of-range preference
  is left untouched until the user explicitly applies the displayed replacement;
  the original value is shown separately in the dialog.

This delegates to Krita's native timed autosave; there is no export timer,
flattening, Save invocation, filename mutation, custom KRA writer, or cleanup
routine here. Native `slotAutoSave()` uses `nativeFormatMimeType()` and
`SaveInAutosaveMode` to write a full layered KRA recovery copy separately from
the saved drawing. Existing native recovery path and collision safeguards
continue to govern file handling. A named writable drawing normally receives
an adjacent autosave; unnamed or unwritable destinations use the engine's
recovery location. See `docs/skrita/recovery.md` for the previously tested native
recovery implementation and its provenance.

**Limits shown in the dialog:** the interval is a scheduling target, not a
durability deadline. Busy images, slow storage, and failed writes can delay a
completed copy. Work after the last completed copy may be lost in a crash. KRA
recovery preserves document/layer content, not the live undo history. Native
autosaves are normally removed by successful saving or a clean close and are
not a version history. Normal Save / Save As remains necessary. Lower intervals
increase native background-save work and storage traffic on large documents.

## Clear Layer

Clears **all** pixels on the active, plain paint layer, including hidden and
off-canvas pixels. The current selection is deliberately ignored and remains
unchanged. Dimensions, image background color, other layers, and layer structure
are unchanged. Clearing an opaque-default paint device also makes its default
pixel transparent inside the same undo transaction, so opaque infinite content
cannot survive an apparently complete clear.

A confirmation names the target layer. Cancel is the default button. The native
undo stack receives one **Clear Layer** step; Undo restores pixels and the
original default pixel, and Redo clears them again. Layer pixels are not
flattened into a replacement document.

The command is disabled when no writable document exists, the image is busy or
saving, Undo is disabled, the active node is not a paint layer, the layer or an
ancestor is locked, alpha or color channels are locked, or the paint layer has
animation or child nodes/masks. Its tooltip gives the reason. The operation
never clears a mask by accidentally treating its paint device as layer artwork.

## Clear Canvas

The confirmation states the scope: **all artwork on all supported paint
layers**, including hidden layers, nested groups, and off-canvas pixels. The
image's native background color, dimensions, layer order/names, blend settings,
visibility, and empty layer/group structure are preserved. The selection remains
unchanged and does not constrain clearing.

**Background to preserve** explicitly chooses either:

1. The native canvas background color only, clearing every paint layer; or
2. That color plus one named plain top-level paint layer, kept byte-for-byte as
   the background. The row number distinguishes duplicate layer names.

No layer is inferred to be a background merely because of its name. Clearing
every paint layer is the initial choice if supported. If that is blocked by a
locked background, the dialog selects and visibly names the first background
choice that permits a complete clear of the remaining artwork. The user can
change the choice before confirming. A locked layer can only be kept, never
implicitly unlocked. No eligible artwork layers means no clear operation.

All remaining nodes must be unlocked plain, nonanimated paint layers or
unlocked, nonanimated groups containing supported nodes. Vector, clone, file,
generator and adjustment layers, reference-image nodes, masks (including local
selection masks), animation, and locked layers/channels block the **whole**
operation. There is no partial “Clear Canvas” that silently leaves unsupported
artwork behind. Converting or restructuring these nodes requires the native
advanced controls and is outside these commands. A background nested in a group
cannot be preserved as the special background choice; it must remain blocked
if locked. This conservative limitation is intentional.

Cancel is the default. After confirmation, the document/image/active-layer
identity and current eligibility are checked again. A nonblocking native image
barrier prevents reading the paint data while operations are active. The target
list must still match the list presented by the confirmation; a changed or
closed document is left alone. A native `KisProcessingApplicator` then queues
one exclusive clear command, which records a tile transaction for each layer.
The applicator supplies projection updates, document dirty state, and one
**Clear Canvas** undo step for the entire operation. No saved drawing is written
by either clear command.

## Verification

`devtools/skrita/test-document-tools.py` is a **static
contract audit**, not a runtime test. It checks the supplied source/API/export
contracts, native autosave routing, and clear-action safeguards without compiling
or launching Krita:

```sh
python3 devtools/skrita/test-document-tools.py
python3 devtools/skrita/test-document-tools.py --ui-library devtools/skrita/local/libkritaui.so.20.0.0
```

The optional library check uses `nm -D -C --defined-only` to verify the public UI
symbols against an existing library. Image/global APIs are checked against their
exported declarations in the checkout. This does not prove plugin linkage or
pixel correctness. Runtime coverage should include the following checks.

- Fresh preference → 30 seconds; pre-existing positive/zero/negative preferences
  preserved; Cancel and restart persistence; change interval with multiple
  documents already open; managed settings and per-document autosave-off state.
- Actual timed native KRA completion and crash recovery of a layered disposable
  drawing; confirm the saved source file is unchanged and UI reports write
  failure. Reuse the native recovery harness rather than manufacturing a KRA.
- Clear Layer / Canvas Cancel; hidden and off-canvas pixels; partial selections;
  opaque default pixels; grouped layers; chosen locked background; duplicate
  names; exact dimensions/background/layer metadata preserved; one Undo and Redo
  restoring/clearing every target's pixel content and dirty state.
- Empty/read-only/busy/saving documents, locked parents/alpha/channels, masks,
  reference/vector/file/clone/animation content: disabled, with no pixel changes.
  Switch/close documents or change target nodes during the modal confirmation:
  no unintended document or additional layer is cleared.
