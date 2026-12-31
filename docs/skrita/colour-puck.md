# Colour puck — ADI-23

This native Qt child component is opt-in through the Skrita workspace. It changes the existing window's Krita foreground and eraser resources; it never edits document pixels or creates a top-level window. Source lives in `plugins/extensions/skrita/colourpuck/`.

## Integration

After creating the existing `kritaskrita` target, add this to its child CMake file (baseline registration remains unchanged):

```cmake
include(${CMAKE_CURRENT_SOURCE_DIR}/colourpuck/CMakeLists.txt)
```

After workspace initialization, construct exactly once per workspace/view pair:

```cpp
#include "colourpuck/SkritaColourPuck.h"
// workspace is the initialized SkritaWorkspace*, view is its KisViewManager*.
auto *colour = SkritaColourPuck::create(workspace, view);
```

The factory returns null if the window's overlay parent is unavailable. Call it after shell initialization; it does not schedule retries. It registers `colour_puck` at `(180,104,64,108)` including the separate 44-DIP Move grip. The workspace owns the controller; the component owns its child widgets. Do not delete its widgets separately. The factory does not install a toolbar toggle. Lagoon's Colour command calls `colour->openSelector()` after validating the pointer, preferably held as `QPointer<SkritaColourPuck>`. This hook opens/raises rather than toggling or committing an existing selector. Brush-controls visibility remains the lagoon/controller's integration responsibility.

The header uses Q_OBJECT and must participate in the module's normal AUTOMOC handling. There is no new plugin factory or metadata file.

## Behaviour and colour management

The 64-DIP swatch opens a child selector with a hue ring, SV square, previous/current swatches, five recent colours from Krita's history, numeric entry, eraser toggle, native sampling, Apply and Cancel. The panel clamps to the central widget and scrolls its content in small windows. Controls retain at least 44-DIP button height; hue/SV adjustments are pointer controls with keyboard focus, not yet keyboard-adjustable sliders.

Numeric input is explicitly **sRGB #RRGGBB**. It constructs a KoColor in Krita's registered RGB8 space and converts to the canvas display renderer's painting colour space. It does not reinterpret document channel bytes as hex. HSV controls use that same explicitly sRGB input domain, with ring/SV rendering through the native display renderer. This is an SDR sRGB selector, not a full HDR/wide-gamut channel editor: original colours retain their exact KoColor/profile until changed, and Cancel restores that exact original. Display conversion is used for previous/current/recent swatches. No lossy display-to-document round trip is used for cancellation.

Wheel/SV press and drag preview via `KisCanvasResourceProvider::setFGColor`; release keeps the edit open. Apply records the colour in native history, closes, and restores prior valid focus. Cancel, Escape, outside press and shell cancellation restore foreground and eraser snapshots. Outside dismissal consumes the press and following release. Resource writes are guarded by workspace/document/node editability. A QPointer guards the original document; switching resources cancels synchronously through the shell before the context changes. No restoration is attempted into a destroyed/different document. Native foreground updates repaint the puck and synchronize selector values.

Transparent paint calls the native eraser resource setter, rather than changing colour alpha. The opening eraser state is restored on Cancel and retained on Apply. Native canvas resource changes synchronize the eraser checkbox while editing.

Pick once hides the panel and selects the real `KritaSelected/KisToolColorSampler`, remembering the previous window-local tool. After the first canvas release, queued restoration lets Krita finish native sampling before restoring the prior tool and reopening the selector. Cancel restores the prior tool only if the sampler is still active, preserving a deliberate external tool switch. Native sampler configuration is preserved: its foreground/background destination, update-colour, palette side effects and sampling configuration are **not overridden**. Consequently guaranteed foreground sampling independent of the user's sampler configuration remains a gap. Native palette additions cannot be rolled back by this component. Ctrl+tip remains a native canvas interaction after dismissal.

Move uses the separate grip, clamps the whole puck, saves on completed release and restores its starting position on cancellation. Shell cancellation handles screen/resize/workspace/document transitions. Wheel/tablet events are accepted and synthesized mouse duplicates suppressed; tablet grip input is translated internally into the same move implementation. Failed mouse capture cancels the wheel/move rather than retaining a stale grab. An active wheel/move cancellation retains the next release for consumption. The event filter only consumes outside presses while a selector transaction is open; there is no permanent canvas gesture recognizer. Text focus accepts ShortcutOverride to avoid painting shortcuts while editing.

## Validation and remaining gates

Source audit used the actual local APIs: `KisViewManager::canvasResourceProvider`, `activeNode`, `canvasBase`, `toolManager`; `KisCanvasResourceProvider::{fgColor,setFGColor,eraserMode,setEraserMode,colorHistoryColors,setColorHistoryColors,sigFGColorChanged}`; `KoColor::{convertTo,toQColor}`; `KoColorDisplayRendererInterface::{toQColor,getPaintingColorSpace}`; `KoToolManager::{activeToolId,switchToolRequested}`; `KisBaseNode::hasEditablePaintDevice`. The sampler ID was checked in its factory, and its release implementation inspected before selecting queued tool restoration.

The requested read-only compiler command was attempted with `podman exec skrita-adi21-compile ...`. The container reports **“can only create exec sessions on running containers: container state improper”**. It was not started/restarted, and no baseline files/configuration/build outputs were changed. Host Qt development headers and the `cmake` executable are unavailable. An isolated CMake-fragment configuration attempt could not run (`cmake: command not found`). Assigned files passed a direct final-newline/trailing-whitespace check; the branch is `skrita/sprint-1`. Therefore no C++ syntax, moc, link, or GUI pass is claimed.

Before enabling the component, compile it against the baseline's imagesplit compiler definitions/includes with the private Skrita include paths and generate header moc; then build/link the actual module. Runtime gates include tablet pointer-ID isolation (current implementation distinguishes tablet versus mouse but not multiple tablet IDs), native one-pick completion ordering, custom sampler configurations and side effects, external resource edits during a transaction, keyboard-only HSV adjustment, invalid numeric input feedback, display-profile changes (currently cancel the edit), accessibility, 800×600/mixed DPI, Wayland grabs, deactivation and destroyed-view teardown. The move grip should also be tested with tablet duplicate events. These are explicit gaps, not completed interaction acceptance.
