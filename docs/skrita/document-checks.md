# ADI-24 document regression checks

## Repeatable native smoke test

From the repository root:

```sh
./devtools/skrita-tests/run-document-smoke.sh
```

Prerequisites: Bash, host Python 3, Flatpak, and an installed `org.kde.krita` containing `kritarunner` and Python scripting. Set `SKRITA_FLATPAK_ID` to test another installed Flatpak build with the same services. The default tests installed upstream Krita, **not this source checkout**. There is deliberately no fallback to a desktop Krita process or a nonisolated executable.

To test the local native installation produced by `devtools/skrita/build-native.sh`:

```sh
SKRITA_PREFIX="$PWD/devtools/skrita/local/install" ./devtools/skrita-tests/run-document-smoke.sh
# With a custom SKRITA_BUILD_ROOT, use "$SKRITA_BUILD_ROOT/install" instead.
```

An explicitly set `SKRITA_PREFIX` must be absolute and contain executable `bin/kritarunner`; an empty, relative, missing, or nonexecutable selection fails with exit 2. It never falls back to Flatpak or installed Krita. Native mode requires the build's Python scripting/Qt5 dependencies and host `timeout`; it does not build anything. It starts with a cleared environment, prefix-only data/plugin/library paths, and disposable HOME/XDG/TMP paths. System dependencies remain accessible: native mode is profile isolation, not a filesystem/network sandbox. No stock user data or inherited resource overrides are used. Both modes force offscreen operation and open no monitor windows.

Negative check (does not launch Krita or Flatpak):

```sh
missing=$(mktemp -d /tmp/skrita-missing-prefix.XXXXXXXX)
SKRITA_PREFIX="$missing" ./devtools/skrita-tests/run-document-smoke.sh
# Expected: exit 2, "Missing executable native runner: .../bin/kritarunner".
rmdir "$missing"
```

Source compatibility was checked against `plugins/extensions/pykrita/kritarunner/main.cpp` (`--script`, `--function`, positional arguments) and `plugins/extensions/pykrita/sip/krita/{Krita,Document,Node}.sip` for the document/pixel APIs used by the fixture. The runner does not accept the desktop launcher's `--resource-location` option; native resources are selected through the prefix's data path and the fresh profile.

The runner creates a fresh temporary profile and a 64 × 48 layered sketch using Krita's native document API. It checks initial pixel writes, saves KRA, closes and reopens it, and checks dimensions, layer order/names/types/visibility/opacity and SHA-256 of every layer's pixels. It also compares the projection before and after reopening. The three layers are opaque paper, sparse ink, and a hidden diagnostic guide. PNG export is decoded using Qt and compared against an independent expected color at **every pixel**, including ink position and exclusion of the hidden guide.

Success prints JSON with `status: passed` and exits zero. Failure, missing result, or timeout exits nonzero. A callback failure cannot be hidden by a successful `kritarunner` exit. Temporary KRA, PNG, settings, cache, resource database, and logs are deleted on exit; redirect stdout to retain the JSON report. Each run starts from a fresh profile, so initial resource/font loading can take time. The process timeout is 120 seconds, with a three-second forced termination allowance for this child only.

The Flatpak invocation disables network, X11, Wayland, session bus and system bus sockets, removes home/host filesystem grants, and grants only the disposable directory. HOME and XDG profile paths point there, display variables are unset, and both Qt and Krita platform selection are forced to `offscreen`. It never opens the user's display, attaches to an existing application, changes real settings, or kills an existing app. Standard Flatpak runtime/system mounts still apply.

## Preliminary baseline result

2026-12-31: **PASS**, installed upstream Krita 5.3.5 (`org.kde.krita`, Flatpak commit `74ecc27e232f75aaec1b9629f72d962d10bf87cf88b56f494bce0367aa7f8f9f`). All three layers survived save/reopen, and all 3,072 PNG pixels matched. Projection SHA-256: `feac8746309a5eac4cb15d23d21bdf668ce922d14915ada4d0e1faced13dbcb0`.

This establishes availability and correctness of the native persistence/export path for this fixture. The pending Skrita workspace implementation has **not** received final UI acceptance. Re-run against the actual packaged Skrita build before claiming a Skrita document regression pass.

## Remaining UI acceptance and recovery/autosave

Perform only in a disposable profile on an explicitly isolated display, or as a user-driven manual check. Record the tested Skrita build revision and results.

- Create a new document through Skrita's UI; verify canvas dimensions, visible active document, and layer panel synchronization.
- Draw with the actual brush/input path on separate layers. Verify undo/redo, selection of the active layer, layer order, rename, visibility, and opacity updates in both canvas and panel. The automated fixture writes pixels directly and does not exercise brush input.
- Invoke Save/Save As from the workspace UI, select KRA, then close and reopen through UI actions. Verify the dirty indicator and unsaved-changes prompts, canvas appearance, layer state, and ability to continue drawing. Check cancel paths without losing the document.
- Invoke PNG export through the workspace UI. Verify path/format options, overwrite and cancel behavior, dimensions, visual composition, transparency when requested, and that the source remains a layered KRA document.
- With two documents open, verify save/export acts on the active document. Exercise a rejected/unwritable destination and verify an actionable error without losing edits.

- In a disposable profile with only disposable sketches, enable autosave, make unsaved edits, and wait beyond the configured interval. Verify autosave files appear in that profile/test document directory. Terminate only the test instance, restart the same disposable profile, and verify recovery offers the expected documents and restores their layer/pixel state. Exercise recover, discard, and cancel separately, then confirm a clean save/restart does not offer stale recovery. Record interval, paths, build revision, and observed results. This requires a controlled manual session; the smoke intentionally deletes its profile and does not simulate crashes.

The native smoke does not cover UI action connections, dialogs, workspace layout, keyboard shortcuts, tablet pressure, GPU rendering, broad color-profile coverage, or arbitrary existing KRA compatibility.
