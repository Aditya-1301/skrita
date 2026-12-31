# ADI-25 offscreen regression evidence

Status: focused automated input coverage passes; full application and real-tablet acceptance remain open. Checked on 2026-12-31, branch `skrita/sprint-1`.

## Reproduce

With a C++17 compiler, Python 3, pkg-config and Qt 5 Widgets development packages:

```sh
python3 devtools/skrita/test-palette-input.py
```

The script extracts `tabletPosition`, `tabletIdentity` and the actual `ReleaseButton` implementation from `SkritaBrushPalette.cpp`, compiles a disposable harness, and runs with `QT_QPA_PLATFORM=offscreen` and temporary config/cache directories. It does not substitute a reimplementation. This deliberately avoids the full Krita build and does not register a parent CMake target. The extraction boundary will fail visibly if the implementation is moved/renamed.

Executed in existing SDK container `skrita-adi21-resume`, using only `/tmp` scratch copies. Baseline from the shared checkout reproduced three failures; after the fixes all 11 assertions passed:

- A stationary release delivered to a sibling activates once.
- An unowned release crossing a button does not activate it.
- Another widget's `UngrabMouse` does not cancel the owner (failed before fix).
- Escape calls rollback exactly once (failed before fix).
- Escape's trailing release does not activate.
- `TouchCancel` cancels an owned mouse sequence (failed before fix).
- Hiding cancels and quarantines release.
- Disabling cancels and quarantines release.
- Application deactivation cancels the sequence.
- A fresh press works after cancellation.
- Tablet release to a sibling plus synthesized mouse press/release produces one action.

Verified fixes: restrict widget/window-specific cancellation events to their owner; cancel on touch cancellation; avoid calling the movement completion/rollback callback again when finishing an already cancelled sequence. Preserve release quarantine until the tail arrives or a fresh press starts.

The modified palette translation unit also compiled successfully (exit 0) using the integrated SDK compile command, a disposable `/tmp/skrita-adi25-plugin` source copy and `/tmp/skrita-adi25-palette.o` output. Existing `/build` headers were read only; no baseline object or build configuration was changed. Python syntax compilation passed.

Qt 5.15.13 offscreen emitted `This plugin does not support grabbing the mouse`. Logical `QWidget::mouseGrabber()` ownership and injected event dispatch worked; these results do not establish native compositor capture or hardware tablet behavior. Tests exercise palette release ownership, not full Krita painting, resource mutation or workspace persistence.

## Event routing and lifetime audit

- Workspace emits synchronous cancellation before document-context notification, workspace restoration and layout reset; cancels on app/window deactivation, parent resize and screen change. Recovery waits for a modal dialog to close. Close-event restoration precedes normal main-window serialization. These are source-reviewed, not end-to-end acceptance passes.
- Brush puck tracks its document with `QPointer` and a disconnectable destruction connection; preview rollback uses cancellation before rebinding. Lagoon similarly disconnects old document connections and retains the navigation controller for rollback. Colour puck guards preview writes with the active document identity and keeps widget/document handles as `QPointer`. Layers detaches its tree model before deleting/rebinding the model. Full document-close/destruction ordering remains an integration check.
- Application filters can see events for every widget/window. Palette cancellation now scopes `UngrabMouse`, `WindowDeactivate` and screen-change events appropriately. The combined harness now covers palette/BrushPuck routing in both filter orders; colour grip, lagoon and reverse ownership still require combined-overlay testing.
- The idle BrushPuck filter-order risk was reproduced and fixed with the combined routing harness described below.

## Combined palette / idle BrushPuck regression

On 2026-12-31 the same command was extended to extract BrushPuck's actual `eventFilter` and widget `event` implementation, alongside the complete production `ReleaseButton`. A Qt-only routing shell substitutes counters for puck resource/editor operations; it does not reimplement either event filter. Application filters are installed in both orders, with events explicitly targeted at the puck. Qt invokes the most recently installed filter first.

Before the fix, palette-then-puck installation failed four assertions: stationary mouse release did not reach the palette; drag preview/completion was swallowed; tablet release did not reach the palette; and a synthesized mouse press started an unintended puck adjustment. The reverse installation order passed. After the fix all 25 assertions pass (11 original plus seven per installation order). Combined cases cover stationary release, drag completion exactly once, Escape rollback/release quarantine, the next palette click, tablet release with synthesized mouse tails, cancelled tablet release followed by a fresh mouse click, and zero unintended puck adjustments.

BrushPuck now consumes unowned pointer events in its widget handler after all application filters have had a chance to route them to their owner. Only nonsynthesized mouse presses can initiate a puck adjustment. Mouse-tail suppression in the application filter requires puck ownership/quarantine, so an idle puck cannot suppress another overlay's sequence. Local event consumption still prevents crossing events from propagating through the puck to its parent.

Reproduced and verified with `podman exec skrita-adi21-resume python3 /src/devtools/skrita/test-palette-input.py /src`; the script uses a unique disposable compilation directory and offscreen Qt with temporary config/cache. The full modified `BrushPuck.cpp` also passed a real object compile with the existing integrated SDK command from `/tmp/skrita-integrated-z2hf9uxm/build/compile_commands.json`, a unique copied plugin tree, matching read-only `/build` generated-header includes, and output/log at `/tmp/skrita-combined-ecdbxhn4/BrushPuck.o` and `compile.log` inside the container (exit 0). `/src` remained read-only; no baseline `/build` or `/opt` writes, lifecycle changes, monitor windows or full build were used.

Limits: the puck resource/editor methods are spies, so this demonstrates production routing and palette state/callback behavior, not native resource rollback, real puck capture, full plugin loading or hardware/compositor delivery. Qt offscreen still reports unsupported native mouse grabbing. Real tablet/Wayland checks, reverse puck-owned sequences and other overlay combinations remain open.

## Outstanding manual / integrated checks

- Real pressure-sensitive tablet on the target Linux X11/Wayland backend: canvas stroke crosses each overlay, release outside window, pen identity changes, pen barrel buttons, synthesized mouse tails, palm contact; zero leaked dabs or duplicate actions.
- Combined overlays: palette drag/release across brush puck, colour grip and lagoon, and the reverse. Verify correct owner sees release regardless of application-filter order.
- During size/opacity/colour/navigation previews: Escape, Alt+Tab, capture loss, hide, reset, recovery, document switch, document close and application close. Verify exact rollback on original document/controller and no stale capture; new document remains unchanged.
- Recovery through toolbar/menu/shortcut, Canvas Only, active modal dialog, missing/corrupt persisted snapshot, restart after interrupted interaction and two windows. Verify normal geometry and reachable menus, and unchanged pixels/undo history.
- Layer model rebinding, edit cancellation and drag cancellation while closing/switching documents; repeated open/close cycles under a memory checker.
- 100/150/200% scaling, mixed-display changes and minimum 800×600 logical size. Verify accessible focus, hit targets and reachable recovery.

No monitor windows, full build, parent CMake changes, baseline lifecycle changes, issue edits or commits were used for this work.
