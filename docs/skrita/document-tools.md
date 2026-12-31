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

## Quiet recovery and save state

Recovery copies run in the background. They do **not** save or name the user's
file, reset the document's modified flag, or remove the native save-on-close
prompt. The default interval and layered KRA recovery writer are unchanged.

Skrita presents a single vocabulary in the compact toolbar, document views,
MDI tabs/subwindows, tab tooltips and application title:

- New unnamed drawing: **Untitled — Unsaved**.
- Named drawing with edits: **drawing.kra — Modified**.
- Named drawing with no pending edits: **drawing.kra**.
- Recovered and read-only documents retain explicit **Recovered** and
  **Read-only** labels. Recovered work still needs an explicit Save.
- The application title ends in **Skrita**. Saving, Save As, switching tabs,
  native title refreshes and recovery/read-only changes refresh these titles.

The toolbar tooltip explains Save versus Save As, the configured recovery
interval (or that recovery is off), and, after an actual recovery job completes,
its outcome. “A recovery copy completed” explicitly allows newer edits to be
pending; it is not a promise that the latest stroke is durable. Success remains
quiet. Recovery errors continue through the native error presenter immediately.

### Native source trace and plugin hook

`KisDocument::slotAutoSaveImpl()` emits `statusBarMessage(QString,int)` for
start and busy postponement; `slotCompleteAutoSaving()` emits completion and
failure messages. `KisView` connects that signal to its defaulted two-argument
`slotSavingStatusMessage` overload. The signal contains no autosave category;
its `isAutoSaving` parameter defaults to false. Moreover, a hidden status bar
causes floating messages regardless of the force-show-autosave preference.
Consequently, changing that preference alone cannot quiet Skrita's popups.

The view-owned `SkritaDocumentTools::ViewPresentation` replaces **only** this
specific document-to-view connection. It suppresses the three localized native
routine messages (start, busy postponement, success) and forwards all other
messages, including manual Save/Save As completion and every write error, with
the original timeout to the native presenter. Matching uses the translated
format's complete prefix and suffix, not an English substring. Unknown future
native messages remain visible. Other receivers and normal Krita windows keep
their native connections and behavior. No global canvas-message preference is
changed. Real recovery completion feedback uses the public
`sigCompleteBackgroundSaving` job's `SaveInAutosaveMode` flag and result.

`KisDocument::caption()` supplies the old **Not Saved** text;
`KisView::slotUpdateDocumentTitle()` copies it to view/subwindow titles, while
`KisMainWindow`'s native `TabBarFilter` calls `KisView::getTitle()` directly for
tooltips. The plugin applies the shared title formatter via document signals
and `windowTitleChanged`, and handles MDI tab tooltips before the native object
filter. Tab tooltips follow the displayed title even after moving tabs. Native
QWidget modified flags and native document dirty state remain intact. Existing
and newly created views are installed separately, once per view, so two views
of one document each receive the appropriate presentation without broad signal
disconnection. No native library source was edited for this change.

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
- Quiet-recovery integration: with Skrita active and a 5-second disposable
  interval, paint through several recovery attempts; start/busy/success must
  produce no floating notifications. Check an unnamed drawing stays **Untitled —
  Unsaved**, a named edited drawing stays **Modified**, and the toolbar tooltip
  reports a completed recovery copy without claiming newer edits are saved.
  Verify the toolbar, native view/subwindow, tab, tab tooltip and application
  title agree; move tabs, switch documents, open a second view/window, and wait
  for native memory-statistic title refreshes.
- Explicit Save / Save As: preserve native success and failure feedback; named
  clean state and the filename update immediately, including Save As between
  two already-clean paths. Cancelled/failed Save must retain the dirty state.
  Close an unnamed/modified drawing after successful recovery and confirm the
  native Save/Discard/Cancel prompt still appears. Recovered and read-only
  documents keep their labels until native state changes.
- Induce an actual recovery write failure in a disposable test directory and
  verify the native error notification remains visible; then restore writes
  and verify recovery resumes. Set interval 0 and test document-specific
  autosave-disabled state: tooltips must say recovery is off. Repeat in a normal
  Krita window/profile: native notifications and titles must remain unchanged.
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
