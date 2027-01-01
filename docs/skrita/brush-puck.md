# Brush puck — ADI-2

Implementation: `plugins/extensions/skrita/brushpuck/`. Native QWidget child overlay; no top-level window, replacement canvas or synthetic paint events. This is implementation pending full module compilation and graphical acceptance, not a runtime sign-off.

## Parent integration

After creating target `kritaskrita`, include this fragment in the existing module CMake file:

```cmake
include(${CMAKE_CURRENT_SOURCE_DIR}/brushpuck/CMakeLists.txt)
```

In `SkritaWorkspace.cpp`, include `brushpuck/BrushPuck.h` and call `registerSkritaBrushPuck(this, viewManager().data())` once at the end of successful initialization. The factory takes explicit `SkritaWorkspace *` and `KisViewManager *`; call only after `overlayParent()` is available. It returns the registered widget or nullptr on failure. Registration ID is `brush_puck`, default geometry `(60,72,88,108)`; its circular centre is `(104,104)`. No parent files are modified by this change. The standalone gesture test must not be added to module sources.

The registered Brush controls toggle can also be used by the lagoon integration; coordinate it with the colour-puck toggle for the specified paired toggle. The shell remains responsible for persisted placement/visibility and layout reset. The widget calls `saveOverlay` after completed movement and explicit toggle only.

## Behavior

Primary mouse/pen press snapshots native window resource size and opacity; pressure is ignored. At 8 logical pixels, larger absolute axis locks (horizontal wins ties). Horizontal size scales by `2^(dx/80)` bounded from 0.01 document pixels to the configured maximum brush size; vertical opacity changes by `-dy/2` percentage points bounded to 0–100. The other snapshot value stays fixed. HUD displays live values and locked axis. Shared `KisCanvasResourceProvider::setSize/setOpacity` update native state; resource-manager signals repaint the puck after toolbar/preset changes.

Click or Space/Enter opens a child numeric panel with 44-DIP spin boxes and Apply/Cancel. Edits are staged until Apply/Enter; cancellation leaves resource state unchanged. Outside press closes and owns its release. Numeric controls have explicit units and accessible names. Painting shortcut overrides are accepted during numeric editing. Focus returns to the previous live visible widget after completion/cancellation.

The visible lower 44×44 grip moves the overlay, clamped to its parent; release persists, cancellation restores its starting position. Workspace cancellation is connected directly. Document destruction, document context changes, deactivation and capture loss restore previews and release only this widget's grab. Availability requires active workspace, read/write document and an editable paint-device node. Existing canvas moves cannot start puck gestures. Captured pen events retain unique device ID; other contacts are consumed. Synthesized mouse duplicates are suppressed during tablet ownership and briefly after pen release. A cancellation retains ownership of the old release; a new physical press resets that tail if the backend dropped release. No fabricated release is sent to Krita.

## Evidence and remaining gates

The standalone C++11 gesture test covers threshold below/exactly 8 DIP, horizontal ties, vertical selection, doubling/halving and size/opacity bounds. Run it independently:

```sh
g++ -std=c++11 -Wall -Wextra -pedantic plugins/extensions/skrita/brushpuck/gesture_test.cpp -o /tmp/skrita-brush-gesture-test
/tmp/skrita-brush-gesture-test
```

It passed in `localhost/skrita-adi21-expanded-sdk:latest` with the checkout mounted read-only, no network/display and a private temporary directory. Host C++ compiler is absent. An isolated Ninja configure reached dependency discovery and stopped at missing `FriBidi_INCLUDE_DIR` / `FriBidi_LIBRARY` (required >=1.0.6). Therefore the Qt/Krita translation unit has not been compiled or linked. No baseline build directory was used; no display, monitor application, commit or issue edit was started.

Required before acceptance: compile/link in the completed baseline SDK; real pen and mouse tests on X11/Wayland (capture failure, unique-ID behavior and synthesized-event timing); editor shortcut routing through Krita's input manager; Escape/deactivation/document close during previews; outside releases and stroke crossing; resize and mixed-DPI cancellation; minimum 800×600 placement, focus and accessibility review. Generic Qt mouse grabbing must be validated against the actual tablet backend; software checks do not establish no-leaked-stroke behavior on hardware. Multitouch adjustment is intentionally not enabled; existing native canvas navigation is unchanged.
