# Brush favourites palette — ADI-6 integration

`plugins/extensions/skrita/brushes/SkritaBrushPalette.cpp` implements a child overlay, not a dock or top-level tool window. This component is ready for integration and runtime review; it has not been compiled or tablet-tested here.

## Build and exact invocation

In `plugins/extensions/skrita/CMakeLists.txt`, after setting `kritaskrita_SOURCES` and **before** `kis_add_library`, add:

```cmake
include(${CMAKE_CURRENT_SOURCE_DIR}/brushes/BrushPalette.cmake)
```

The fragment appends the source and Qt resource output to `kritaskrita_SOURCES`. It supports the repository's `QT_MAJOR_VERSION` 5/6 choice. It embeds the existing `devtools/skrita-brushes/presets.json` directly under `:/skrita/brushes/presets.json`; it does not copy or maintain a second inventory. The JSON is a configure dependency and an rcc input. Continue linking the plugin to `kritaui` as before.

In `SkritaWorkspace.cpp` include:

```cpp
#include "brushes/SkritaBrushPalette.h"
```

At the **end of `SkritaWorkspace::initialize()`**, after `m_initialized = true`, the overlay parent and toolbar are ready, and the first document context has been established, call once:

```cpp
createSkritaBrushPalette(this, viewManager());
```

`KisActionPlugin::viewManager()` supplies the owning manager. Alternatively the factory accepts the manager already held by the caller. It returns the registered widget or `nullptr` on failure; the overlay parent owns it. Do not call on each workspace entry. The factory creates a `QAction` named `skrita_toggle_favourites` and calls:

```cpp
registerOverlay("favourites", palette, QRect(16, 72, 64, 620), toggle);
```

The workspace's existing `registerOverlay` inserts this action before Reset layout in the compact toolbar and connects its trigger to visibility, clamp and persistence. **Do not add a second toggle connection.** The action is deliberately not checkable because the current workspace API does not publish overlay visibility changes. The header close button hides and saves; the toolbar action reopens it. Lagoon integration should trigger this same action, obtainable by `palette->findChild<QAction *>("skrita_toggle_favourites")`, rather than changing visibility directly. Positions and visibility remain under workspace ownership; completed header moves call `saveOverlay("favourites")`. Workspace reset uses its registered default rectangle.

## Resource and state behaviour

The eight initial entries and their order, sizes, engines and identities come only from the JSON. Active installed `paintoppresets` are enumerated through `KisResourceModel`, with both inactive resources and disabled storages excluded. Broken/invalid resources and wrong engines are rejected. Resolution uses exact MD5, then filename, then stored name; no `bestMatch` or generic default is accepted. Identical MD5 candidates are interchangeable. Ambiguous filename/name candidates prefer exactly one installed `Krita_4_Default_Resources.bundle` candidate; otherwise the tile remains unavailable. MD5 here is Krita's compatibility identity, not a security check. Bundle provenance and preservation requirements remain in [brushes.md](brushes.md).

Tiles use installed preset thumbnails, accessible role names and tooltips. A border and check mark identify the native current resource by database ID; the temporary native eraser mode is labelled separately. Preset and effective-composite notifications refresh selection. Selection calls `KisPaintopBox::resourceSelected`, the same public slot used by native preset controls, so editor/tool state, dirty-preset behaviour and native per-preset settings remain in charge. First role selection applies its inventory size once; later selections retain native behaviour. The first editable workspace entry selects the inventory default and initial opacity once per user, without replacing later workspace-entry settings. Removal does not alter or delete the installed resource or current brush.

`QSettings` in the application's normal settings scope stores `skrita/brushes/favouritesV1` as compact JSON, per-role `initialized` flags, and `defaultInitializedV1`. Additions, removals and replacements persist across launches. An explicitly empty list stays empty. The minus button removes the last clicked favourite, falling back to the current native preset. This also permits removal of a missing tile after dismissing its replacement picker. If neither exists, it does nothing. Missing tiles remain actionable and open a replacement picker. Plus opens the native `KisPresetChooser`, with an explicit Use selected brush button and Cancel. Selection within the chooser never changes the canvas brush. Replacement/addition stores MD5/filename/name/engine rather than an installation-specific resource ID. Replacements do not receive starter role sizes. The picker is a clamped sibling child overlay with explicit lifetime management, and is hidden on workspace exit, document changes and cancellation.

## Input and layout

Each action target is at least 44 DIP, with 48 × 48 favourite tiles. Explicit up/down buttons scroll the favourites in 56-DIP steps, leaving a full 48-DIP viewport width rather than reserving a native scrollbar gutter. There is no reordering. Header drag clamps within the overlay parent and saves only a completed move; cancellation restores its start position. All geometry is logical Qt pixels.

Buttons accept tablet sequences, track the initiating tablet ID, consume synthesized mouse duplicates, and act only on a stationary primary release. Drags of 8 DIP or more do not select. The application event filter retains UI sequence ownership across widget boundaries; Qt mouse capture is requested and failure cancels activation. Escape, capture loss, deactivation, display change, document context change and workspace cancellation suppress activation. A cancelled owned sequence is consumed through its release. Touch on these controls is consumed to avoid palm-triggered selection. Native keyboard activation/focus remains available; buttons return focus to the previous widget without stealing focus from the native chooser. No canvas events are synthesized and no canvas stroke is forcibly ended.

## Verification and remaining integration work

Verified against the actual checkout headers and native selection implementation: `KisResourceModel`, `KisPaintOpPreset`, `KoResource`, `KisPresetChooser`, `KisPaintopBox::resourceSelected`, `KisCanvasResourceProvider`, `KisViewManager`, and `SkritaWorkspace::registerOverlay`. The inventory verifier and a Python resource-path/source-list inspection pass without building Krita. An attempted isolated CMake check was blocked because `cmake` is absent. A C++ compiler, Qt development headers, moc and rcc are absent on this machine, so compilation and event-driven UI tests remain outstanding.

The parent owns the two integration edits above; check their current state before adding them because integration may occur concurrently. Run an actual plugin build after integration. Test native selection changes, E state, disabled bundles, duplicate names, replaced/missing brushes, add/remove and restart persistence; then pen/mouse duplicate routing, release outside the window, deactivation, capture failure and mixed-DPI changes on the target X11/Wayland backend. Real pressure-sensitive strokes and brush-feel/licence acceptance remain as documented in the inventory. Native chooser internals retain native input handling; the custom release/capture logic covers palette action buttons and move grip.

The expanded close/move/scroll/add/remove controls make the palette taller than a bare eight-tile strip. It scrolls rather than shrinking targets. The workspace must clamp its full rectangle for small windows; the current factory registers a 64 × 620 default. Below 900 DIP the interaction spec requests initial auto-hide; the current workspace registration API does not accept a default-visibility hint, so that responsive policy remains a parent integration item. No separate monitor windows, parent source edits, commits, network downloads or whole-fork build are part of this component.
