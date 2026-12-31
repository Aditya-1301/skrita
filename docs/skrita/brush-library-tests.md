# Brush Library regression tests

Run from the checkout on a Linux host with rootless Podman and the already-built
`localhost/skrita-sprint1-ready` image:

```sh
python3 plugins/extensions/skrita/brushes/tests/run.py \
  --module devtools/skrita/local/kritaskrita.so \
  --output /tmp/skrita-brush-regression
```

The default module is the local plugin built by `devtools/skrita/build-container-plugin.sh`. The output directory must not already exist. Omitting `--output` allocates a new
temporary evidence directory. The host needs Python 3; the image needs Krita with
PyKrita/PyQt5, Python 3, `timeout`, `xvfb-run`, Xvfb and xauth. No compiler, native
probe library, test-only production actions or instrumented module is used.
`--image` selects another pre-existing compatible image; the runner never builds,
updates or pulls an image (`--pull=never`). A missing image fails during inspection.

## Isolation and execution

Every invocation creates a fresh, automatically removed container with no network,
a read-only root filesystem, dropped capabilities, and private `/tmp` and `/run`.
The only host mounts are the read-only checkout at `/src`, the read-only supplied
module at `/opt/skrita/lib/x86_64-linux-gnu/kritaplugins/kritaskrita.so`, the current
read-only action file at `/opt/skrita/share/krita/actions/skrita.action`, and the
new writable evidence directory. No host X socket, display, session bus, profile
or artwork is mounted. SELinux relabelling is disabled instead of modifying source
labels. Xvfb runs inside the container, with its own xauth cookie and TCP disabled.

The runner exports `SKRITA_WORKSPACE=1`, `SKRITA_PREFIX=/opt/skrita`, and a new
`SKRITA_PROFILE` under the container's private `/tmp`. It invokes
`/src/devtools/skrita/launch.sh --nosplash`; the launcher owns HOME, XDG and resource
isolation. The test extension is installed only in that disposable profile's
`resources/pykrita`, with `PYTHONPATH` explicitly pointing there. This respects the
launcher's `--resource-location` argument. The same disposable profile is retained
for three separate Krita processes, then destroyed with the container:

1. **library** checks eight defaults, real installed icon grid, category/search
   and no-match state, native category/storage popup dismissal, pointer hit tests,
   click/press/cancellation semantics, public active preset name and filename,
   keyboard browse/Enter, current preset feedback, convergent overlay stacking
   with the real Properties panel also open,
   explicit/duplicate Add, real set paging and endpoint disabling, portable favourite identity, repeat selection and
   double-click, both real Properties buttons and real close control, Escape,
   and an actual 800×600 viewport.
   The tablet-feedback checks also compare a compact category with the native
   library's actual tag URL/resources, pin from both library and palette, unpin
   without changing favourites, walk All to its last page, resize with the visible
   corner (including Escape rollback and keyboard resizing), and verify current
   preset feedback for an unpinned brush while both palette and library are hidden.
2. **restart** checks restored corner-resized geometry and pinned tag URLs before
   any layout reset, all nine persisted identities, thumbnail resolution and the
   active preset selected by the restored favourite; opens real Properties,
   removes the restored favourite and verifies it remains installed in the grid.
3. **removed** checks that a second restart retains the removal and the resource
   is still installed.

Each process also checks simplified workspace continuity, unchanged document
pixels and clean state, document-switch cancellation, and clean document/window
teardown. The extension observes the production QAction's `triggered` signal;
it never substitutes an action, panel, preset chooser, or canvas. All Properties
paths verify the actual panel and selected preset label. Button and grid clicks
check actual global pointer hits before sending QtTest input. Native canvas
messages use input-transparent windows that `QApplication.widgetAt()` can still
report as hits; clicks wait up to six seconds for their normal fade, without
hiding, disabling or deleting them. Other overlapping widgets fail the hit check.

Each launch has a 150-second timeout plus a five-second kill grace. A missing or
failing report, timeout, crash or nonzero process status fails the host command.
Later phases do not run after an earlier phase fails.

## Evidence

`manifest.json` records the image ID, supplied module SHA-256, current action
SHA-256 and runner/probe/launcher hashes. `report.json` contains phase exit codes,
all executed assertions and the aggregate result. The host also checks that
the module and action hashes remain unchanged through the run. Each phase also emits a JSON
report and a combined stdout/stderr log. `expected.json` captures the portable
identity, complete favourite list, pinned tag URL and final palette geometry
added before restart. Large/small viewport PNGs and failure PNGs provide
supporting evidence; assertions, rather than screenshots, determine the exit code.

## Limits

QtTest/Xvfb verifies desktop mouse and keyboard paths, not a physical tablet,
pressure, compositor behaviour, GPU rendering, DPI variants or touch gestures.
Installed resource counts and native categories depend on the chosen image's
bundles. The test deliberately chooses a uniquely named installed resource and
compares its public PyKrita name and filename. PyKrita does not expose the live
preset database ID, so this does not prove identity for colliding names/filenames.
The native selected-row ID is checked separately. No resource-ID probe is loaded.

These tests cover library/Properties integration, not the full Basic/Advanced
engine editor, scratchpad rendering or global engine locks. A failed assertion
stops that phase, so unexecuted later assertions are not implied to pass.

## Current tablet-feedback validation

The integrated feedback build passed 279 checks on a private Xvfb display.
The library phase passed 218 checks, restart passed 39 and removed passed 22.
All three app processes exited successfully. Coverage includes real toolbar
clicks at 800 × 600, category pin persistence and brush palette resizing.

Run the three-phase probe above after rebuilding the integrated module.
It requires the actual paging controls, tag pins, resize grip and current brush
indicator. Missing controls fail the run.

For a fast, GUI-free syntax check that writes no files:

```sh
python3 -c 'import ast,pathlib; [ast.parse(p.read_text(), filename=str(p)) for p in pathlib.Path("plugins/extensions/skrita/brushes/tests").glob("*.py")]; print("Python test syntax: OK")'
git diff --check -- plugins/extensions/skrita/brushes/SkritaBrushPalette.cpp plugins/extensions/skrita/brushes/SkritaBrushPalette.h plugins/extensions/skrita/brushes/tests docs/skrita/brush-library.md docs/skrita/brush-library-tests.md
```

## Historical verified run — 2026-12-31 (before tablet-feedback changes)

The combined uninstrumented production module passed all 177 assertions: 122 in `library`, 36 in `restart`, and 19 in `removed`. All three Krita processes and the host runner exited 0. The installed grid contained 144 presets. At 800×600, the library was bounded to `(124, 0, 420, 554)` inside an 800×554 overlay parent. The module and action hashes were unchanged before and after execution.

- Image ID: `4ea753af5ab89160e1a9ce4db34fc4c4bd9327a0f6b070fc3c68cd6d4af60930`
- Production module SHA-256: `56ea8ea1e04bd88e7ead376ae82bcb53ae9ff94a2451e851d86bd7c08552085d`
- Action file SHA-256: `44b53a99ba9360ec263f25a7c901b85ef13f033ee3927a93f5840b28e5c1afc2`

Raw reports, logs, source hashes and viewport captures from this run are in `/tmp/skrita-brush-regression-production-10`. Re-run the command above to regenerate evidence after changing the module or checkout.

No functional product defect was reproduced by the completed suite. Native Qt/Krita diagnostic warnings remain in the logs; the processes closed successfully. Input-transparent canvas messages faded naturally before the relevant hit assertions (850–950 ms in this run). The coverage limits above still apply.
