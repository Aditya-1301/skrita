# Working on Skrita

Skrita is a canvas-first desktop painting workspace built on Krita. Autodesk SketchBook desktop is the reference for the default experience. The user's explicit decisions take precedence. Apply them across related controls, test drawings and future changes without asking the user to repeat them.

## Start with the reference

- Before changing a workflow, inspect the relevant SketchBook reference material, previous feedback, Linear acceptance criteria and current implementation. Check adjacent controls for the same problem. Use available screenshots for appearance and observed behaviour for interaction. Flag genuine uncertainty instead of claiming parity from a screenshot.
- Match placement, dimensions, spacing, icons, labels, default visibility, active states and behaviour. Follow a complete interaction through hover, press, drag, release, cancellation, dismissal and reopening. Check what happens to focus and the next canvas stroke.
- Reuse shared Qt controls, styling and actions. Avoid unsolicited redesigns, extra controls and alternative workflows. Resolve routine details from the reference independently. Ask only when a consequential decision remains unresolved.
- Compare the running result with the reference before handoff. Report concrete discrepancies and unverified interactions. A compiling widget or a passing synthetic click alone cannot establish parity.

## Workspace behaviour

- Keep File and Window in a dedicated fixed header row. The drawing toolbar floats independently over the canvas below the document tabs. Give each floating surface a drag handle and a corner × that hides just that surface. Restore it from Window at its saved position. Verify the rendered layout and hit targets, including with the toolbar hidden.
- The top menu bar must let the artist independently hide and restore every optional workspace surface, including the toolbar, lagoon, brush strip, brush library, brush properties, brush and colour pucks, colour palette and Layers. Inventory new surfaces as they are added. Keep a reachable way to restore hidden controls without resetting the layout.
- Keep menu checks, toolbar buttons, close controls and actual visibility synchronized. Preserve placement and visibility across document changes and restarts. Test a cleared canvas, then restore one component at a time. Hiding UI must preserve tool selection, brush settings, artwork and undo history.
- Keep visibility separate from tool activation and optional feature availability. Opening brush controls must not select a different brush. A pen gesture belongs to the control or canvas where it began. Verify no stray marks, duplicate clicks or stuck input on release or cancellation.
- New drawings use one transparent, editable paint layer over canvas paper. Expose background colour and transparency without adding a second, paintable background. Preserve existing user layers. Use the real New Drawing path for acceptance fixtures.

## Preserve Krita behaviour

- Prefer the Qt Widgets extension in `plugins/extensions/skrita/`. Bind to native actions, models and services for painting, selection, layers, undo, file operations, export and recovery. Keep stock Krita's profile separate.
- Keep changes outside the extension small and isolated. Explain the concrete problem, why the extension cannot solve it, and how the change was verified. For native defects, reproduce against a baseline where possible and add a focused regression test. Avoid replacing file formats, autosave logic or rendering for a UI request.
- Use disposable copies for file tests. Check layer structure, pixels, colour profile, modified state, cancelled operations and recovery as relevant. Distinguish file access restrictions in the container from format support.

## Work efficiently and verify delivery

- Deliver the requested interaction first. Use the shortest relevant build and test loop. Expand coverage for shared behaviour and data safety. Record unrelated problems in Linear without turning them into detours. Investigate slowdowns with a representative reproduction before changing the engine.
- Use isolated displays and disposable profiles by default. Open windows on the user's monitor only when authorized. Reserve physical testing for behaviour that needs it. Never require extra pen force to pass a test.
- Rebuild affected components and update the local app-menu installation after code changes. See [launcher](docs/skrita/launcher.md) and [verification](docs/skrita/sprint-1-verification.md). Verify the actual artifacts the shortcut loads. A Git push alone does not update compiled components. Leave running artwork untouched.
- Keep Linear aligned with the observed results. Separate automated coverage, physical observations and remaining gaps. Close only criteria supported by evidence. When asked to push, verify the remote revision and report any outstanding changes.
