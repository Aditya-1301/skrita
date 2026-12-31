# Brush Properties — sprint 1

The dedicated child-floating panel follows the Basic/Advanced organization in [Sketchbook Brush Properties](https://help.sketchbook.com/docs/introduction-to-brush-properties) and the [desktop getting-started guide](https://www.sketchbook.com/blog/getting-started-on-mac-and-windows). It stays in Skrita. It does not open the full native preset-editor popup or restore the normal workspace.

## Integration

Include `brushproperties/BrushProperties.h` and call:

```cpp
registerSkritaBrushProperties(this, viewManager());
```

Call once per `SkritaWorkspace`, after its overlay parent and resource provider exist, before creating the Brush Palette so its Properties buttons can discover the action immediately. The function returns the initially hidden `QWidget *`, owned by `overlayParent()`, or `nullptr` when its dependencies are unavailable. Repeated registration returns the existing panel.

After `kis_add_library(kritaskrita ...)`, add:

```cmake
add_subdirectory(brushproperties)
```

The subdirectory adds `BrushProperties.cpp` to the existing `kritaskrita` target. It uses that target's Qt5/Krita include paths and `kritaui` linkage. No additional plugin or action XML is needed. Root CMake/workspace integration belongs to the parent task; this component owns only this directory and this document.

The action is registered through `KisViewManager::actionCollection()->addAction()` with object name **`skrita_open_brush_properties`**. Triggering it opens/raises the panel; it is not a toggle. The panel object name is **`skrita_overlay_brush_properties`**, consistently used for creation and duplicate lookup. It is an ordinary `Qt::Widget` child, not a tool window or dock. Its title grip moves it within its parent; resizing or changing tabs clamps it to the available parent area. Basic and Advanced content scroll when space is limited. Placement is session-local.

The overlay prefix prevents the workspace from mistaking this panel for a native stacked page. A single queued raise follows batches of registered palette/puck raises; other transient panels do not trigger that mechanism, avoiding mutually repeated raises.

## Operational controls

- **Basic Size:** logarithmic slider plus a numeric value in document pixels. The numeric range uses `KisImageConfig::maxBrushSize()` and expands to display a larger existing native value accurately.
- **Basic Opacity:** slider and numeric percentage, backed by `KisCanvasResourceProvider::setOpacity()`.
- **Basic Flow:** slider and numeric percentage only for `paintbrush` (Pixel) and `tangentnormal`. Those engines actually install `createFlowOptionWidget()` in this source tree. Color Smudge and other unverified engines do not receive a decorative Flow control. The base `uniformProperties()` advertises flow for every engine and therefore is deliberately not used as a capability test.
- **Native stroke preview:** `KisScratchPad`, using the current view's native resource provider, foreground/background colors, active preset, size, opacity, flow, gradients and textures. Draw with the mouse or stylus; Clear clears only the scratchpad. Preview marks do not change document pixels. The engine's `supportScratchBox()` decides availability. Engines requiring a full canvas receive an in-panel explanation and a disabled scratchpad.
- **Advanced:** a separate, factory-created `KisPaintOpConfigWidget` from `KisPaintOpRegistry`, initialized with the global resources interface, native canvas resources interface, current image and active node. Actual engine pages supply tip, spacing, pressure curves/sensors and other dynamics where that engine implements them. This is the full native engine widget in a local scroll area; it is not a cross-engine property translation.

Basic changes reach the native resource provider immediately. External native changes synchronize the displayed values. Advanced changes write atomically to the current preset's existing settings object using `KisPaintOpPreset::UpdatedPostponer`, `resetSettings()` and `writeConfigurationSafe()`, preserving the native settings listener and resource converters. LOD availability settings, normally owned by the outer native preset editor, are preserved separately. Programmatic reads are guarded against writeback; uncompressed native preset notifications schedule a read without a feedback loop.

## Editing, close and cancellation

**Both tabs edit live session state.** The panel says so. Close and Escape dismiss the panel and retain values already applied. There is no staged Apply button, no promise that Cancel rolls back a brush, and no preset-disk save or overwrite action. The preset remains the native installed resource with native dirty-session semantics; changing presets follows Krita's own dirty-preset preference. Use a separate, explicit preset-saving workflow to make a permanent preset resource.

Basic numeric fields disable keyboard tracking: Enter/focus completion applies a value; Escape, closing and context cancellation discard unfinished Basic text. Advanced numeric editing retains the native widget's own commit behavior. Document changes, preset changes, deactivation and close stop local interactions. Cancelling a Basic slider/spinbox gesture ends its native repeat/drag state, releases only its owned capture and consumes its abandoned mouse tail so it cannot edit a newly selected document. Previously applied values are retained. The native scratchpad ends active strokes before context rebinding. No canvas, node or image is owned by the panel.

Preset and active-node signals rebuild the engine widget with the current image/node. Document context changes drop incomplete input and rebind; no active document disables editing. View teardown releases the scratchpad before its resource provider is destroyed. Shortcut override inside the panel protects editing from canvas shortcuts. Close restores the previous visible focus widget.

## Native global brush-option locks

Krita's whole-engine writer wraps option output in a global locked-properties proxy. A newly constructed option widget's `isLocked()` flag alone does not discover locks created by another editor. `KisLockedProperties` itself is not exported by this SDK and cannot be called from this plugin.

This panel instead uses the same per-option `startWriteOptionSetting(KisPropertiesConfigurationSP)` enumeration used by native `lockProperties()`, then checks its keys through the exported `KisLockedPropertiesServer::hasProperty()` API. Only matching option pages and their enable checkboxes become read-only. Other pages stay usable and keep their native enabled/checked conditions. Existing locks are retained; native lock/unlock commands are disconnected locally because this panel does not implement the outer preset editor's save/drop-lock workflow. The panel explains these restrictions. Basic resource setters retain Krita's existing shared-lock behavior, also explained when locks are present. No application-wide lock settings are cleared, copied or replaced.

## Verification and known limits

The native suite uses a **separate** `localhost/skrita-sprint1-ready` container, a read-only source mount, private XDG/HOME directories and Xvfb. It does not use an existing GUI runtime, host display, monitor configuration or user profile. The build uses `/build/compile_commands.json`, the actual Qt5 SDK and the native plugin linker command with `--no-undefined`; no Qt6 stub compilation is involved. The test harness freezes the plugin source first. Container-only actions exercise the real exported global lock APIs; those actions are absent from production source.

To reproduce in a fresh disposable container with the source mounted read-only at `/src`, run:

```sh
python3 /src/plugins/extensions/skrita/brushproperties/tests/build_native.py
```

The image must contain the existing `/build` objects/metadata, installed `/opt/skrita`, Qt5 compiler tools, Python bindings, `xvfb-run` and Xvfb. On SELinux hosts, disable labeling for the disposable container rather than relabeling the source mount. No network is needed. Reports/captures are written to `/brush-properties-result/`, logs to `/brush-properties-native.log`, the frozen-source hash manifest to `/integration/source-hashes.json`, and the test plugin to `/integration/kritaskrita.so`. The test binary includes lock-test actions and is an evidence artifact, not a release build.

Verified behaviors include live Size/Opacity/Flow and external synchronization; foreground-colored native preview without document changes; real Pixel pressure dynamics; Pixel-to-Color-Smudge settings replacement and Flow hiding; preservation of global locks while unrelated options remain usable; Escape and reopening; document switching, an abandoned Basic drag, document close and clean application exit; and pointer hits above visible pucks. The final shipped-harness run passed all 34 checks and exited with status 0, including the real Brush Library-to-Properties action and pointer hits on both panels. Host evidence is retained at `/tmp/skrita-brush-properties/evidence-final/`: `report.json`, `native.log`, `source-hashes.json`, Basic/Advanced/preview PNGs, and `kritaskrita-test.so`. The separate container is named `skrita-brush-properties`. The source manifest identifies the exact complete plugin snapshot used for that run; later concurrent workspace edits require their own integration validation.

Limits: Flow is intentionally verified for two engines only. Advanced widget contents and scratchpad support vary by engine. The native categorized-list header delegate used application-global colors, so only those headers use a local-color delegate; native option row rendering and interactions remain intact. Tests exercise Qt mouse input in Xvfb, not physical tablet hardware or a real multi-monitor setup. There is no generic tip renderer, universal dynamics mapping, permanent preset-saving UI, or persisted panel position in this sprint.
