# Brush Library and favourites

`SkritaBrushPalette.cpp` owns the compact favourites strip and a separate sibling child Brush Library. The strip starts with the same eight inventory brushes. The labelled **Brush Library** button is in the strip header; the existing plus button also opens the library. The panel is clamped within the current window, uses Qt widget ownership and does not create a dock, popup, separate application window or replacement canvas.

This document supersedes the earlier picker workflow described in `brush-palette.md`.

The interaction follows the library and properties sections of the [official SketchBook desktop getting-started guide](https://www.sketchbook.com/blog/getting-started-on-mac-and-windows): a compact palette, an independent full library, a current-brush preview, and properties reachable through an explicit control or repeated brush selection. Skrita uses its existing original geometric icons and the installed Krita resource thumbnails.

## Selection and resource access

The library embeds `KisPresetChooser` in thumbnail-grid mode. Native category/tag selection, search, tag options, resource context menus, storage selection and keyboard navigation stay available. Category and search fields have accessible names and 44-DIP minimum heights. It displays the current canvas brush name and thumbnail; the native grid and favourites keep their selected-resource feedback.

A single released click on any installed brush selects it immediately through `KisPaintopBox::resourceSelected`. It does not need to be a favourite. The library stays open for browsing; close it to draw. Keyboard navigation browses the grid and Enter activates its current resource. Filtering, searching and programmatic highlight updates never apply a brush: `resourceSelected` is deliberately not connected to canvas selection, because native filtering emits it as well as user navigation.

Selection revalidates the exact database resource ID and engine against the model of valid, active resources in active storages, excluding broken resources. This preserves the clicked resource even when two installed resources have matching names or contents. Stored favourites retain the existing portable MD5/filename/resource-name/engine identity and resolution policy; database IDs are never persisted.

**Add to favourites** explicitly pins the selected installed brush. Duplicate favourites are not appended. Selecting a missing favourite opens a replacement session with an explicit **Replace favourite** action. Replacements retain the starter role and use native preset settings. Removing a favourite leaves the resource installed. Add, replace and remove use the existing `skrita/brushes/favouritesV1` JSON settings key; the inventory, one-time starter defaults and per-role initialization settings are preserved.

## Brush Properties integration

The strip and library expose **Brush Properties**. Clicking an already current favourite or current library brush again, or double-clicking a library brush, uses the same entry point. The factory does not create a properties panel or switch workspace. It triggers the optional parent-owned `QAction` whose object name is `skrita_open_brush_properties`, resolving through the view action collection and then the owning window. The controls remain disabled when that action is unavailable or disabled. Its changed signal refreshes availability once discovered. The library closes before the action is triggered so the parent can raise its own panel.

## Pointer routing and lifecycle

Custom buttons retain complete primary mouse/tablet sequence ownership: activation on stationary release, device tracking, mouse capture, synthesized-mouse suppression, drag threshold, touch rejection and cancellation on Escape, deactivation, context change or capture loss. The native chooser retains native grid, scrolling, keyboard, dropdown and context-menu input. The transient library uses the workspace overlay naming convention and queues a single raise after sibling raises so its controls stay above pucks, with no reciprocal raise on its own z-order events. Native category/storage popup activation does not close the owning library; Escape dismisses the active native popup before it dismisses the library.

Closing the strip, leaving Skrita, switching/closing a document or cancelling workspace interactions closes the sibling library and clears the header toggle. No canvas events are fabricated. The sibling and references to its child widgets are guarded with `QPointer`. Teardown disconnects external signals, clears saved focus, cancels captures and deletes the sibling if it still exists. Individual release-button destruction removes its application filter and clears focus/callbacks before cancelling the owned sequence.

## Validation

See the evidence recorded below for actual Qt5 build/runtime results. Physical tablet pressure, backend-specific synthesized-event timing, mixed DPI and real brush feel still require hardware acceptance. The parent-owned properties panel is outside this component; the library tests use a probe QAction to verify the integration contract.

Validated on 2026-12-31 in the separate `skrita-brush-library-check` container from `localhost/skrita-sprint1-ready:latest`, with networking disabled, its own source snapshot and incremental `/build`, a private Xvfb display and disposable profiles. No host display/Wayland/DBus sockets, tablet profile or artwork were mounted. The actual module compiled and linked with Qt **5.15.13** against the updated shell snapshot that removes public stock-workspace actions. The tested palette `.cpp` and `.h` match the shared checkout byte-for-byte.

- **59/59 runtime assertions passed**, process exit 0: 144 installed thumbnails; eight default favourites; native category/storage dropdown open/dismiss; search and no-match handling; filtering without canvas changes; no brush activation on press or outside release; exact database-ID selection on click; keyboard browsing and Enter activation; explicit Add and portable persistence; duplicate prevention; repeated selection and double-click properties action; release/cancel safety; search/combo/grid pointer hits above pucks; stable z-order after sibling raises and a visible overlapping transient sibling; bounded 800×600/1440×900 layout; unchanged pixels/dirty state; document context cancellation and normal close.
- **8/8 separate-launch persistence/teardown assertions passed**, process exit 0: restored ninth favourite and thumbnail, native selection of the restored resource, disabled properties control when the parent action is absent, persisted removal while the resource remains installed, and safe document/window teardown when the library sibling is explicitly destroyed first.
- Screenshots at both window sizes were inspected. The library stays above pucks and lagoon. The existing workspace intentionally auto-hides favourites below 900 DIP; the test reopens the strip through its toolbar action before opening the library.
- The Xvfb image has no window manager. Test clicks explicitly activate their window before delivering synthetic Qt events, matching native click activation after popup dismissal. This does not change production deactivation/capture cancellation.

Host evidence: `/tmp/skrita-brush-library-evidence/` contains `build.log`, both JSON assertion reports and runtime logs, source/binary hashes, the executable test harnesses and the two screenshots. Tested module SHA-256: `1c2b399386a8201d2f9f6e72b5034300503d26f23fa4b5b92db5b14ec605e224`.

The run reports existing native Text Properties QML/negative-timer diagnostics and postponed-connection warnings during document teardown; the checked processes close with exit 0. The actual parent-owned properties panel and full final combined build remain parent integration checks: this component validates its QAction contract and a generic overlapping sibling, not the separately owned properties panel's contents. Physical pen input, pressure, X11/Wayland capture behavior and mixed-DPI interaction remain hardware acceptance work. No running tablet app, real profile or artwork was touched, and this component made no commits, pushes or issue edits.
