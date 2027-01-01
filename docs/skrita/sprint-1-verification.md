# Sprint 1 Linux verification, 2027-01-01

Local development build from `b3bc6e6558e84d5a631831b2fc868a942b6d75f6`
plus the desktop identity, launcher and test changes in this checkout.
All drawings were disposable. GUI probes used private Xvfb displays on Linux
with Qt 5, XCB and software rendering. The host monitor was never a test target.

| Input | SHA-256 or image ID |
| --- | --- |
| localhost/skrita-sprint1-ready | `4ea753af5ab89160e1a9ce4db34fc4c4bd9327a0f6b070fc3c68cd6d4af60930` |
| kritaskrita.so | `d8479aadc2b915fa4ffc4629eefd0c5143ae6267e43579518fc894f7a895b8d6` |
| kritatooltransform.so | `5099d3cfdd4192166500ea588fe110a24b22c427485955b5af3e8b90c909ea26` |
| libkritaui.so.20.0.0 | `a19c262c35aade4e5ccd03dde7d0c9e9e6891f4eab47d012245aea0006d4b113` |
| skrita.action | `44b53a99ba9360ec263f25a7c901b85ef13f033ee3927a93f5840b28e5c1afc2` |

Follow [the launcher instructions](launcher.md) to prepare the two modules and
fixed native library. Use a fresh output directory for each invocation.

```sh
python3 devtools/skrita/verify-sprint.py /tmp/skrita-check
python3 devtools/skrita-tests/recovery/run.py \
  --plugin devtools/skrita/local/kritaskrita.so \
  --native-library devtools/skrita/local/libkritaui.so.20.0.0 \
  --output /tmp/skrita-recovery-check
```

Check the exit status, manifest and individual logs. An early development
matrix failed the input stability check while its test scripts were changing.
The layer extras process also crashed on shutdown after 57 passing assertions.
The harness now waits for each document to finish and processes close events
between documents. The isolated rerun passed and exited normally. This does
not establish the cause of the original crash.

## Integration results

The final 15 non-timing cases ran in five batches. All exited 0. The five
manifests matched on revision, image and all hashed inputs and each passed
the unchanged-input check. The timing runs used the same measurement code
and ran separately before the final workflow changes. Local artifacts are in
`/tmp/skrita-s1-verify/` and may disappear when temporary storage is cleared.

* Desktop installation passed desktop-file-validate. Running the installed
  command twice against a private profile reopened a spaced KRA path and
  restored the hidden Layers setting. The real desktop menu was not exercised.
* Shell continuity passed 376 clean, 376 damaged-state and 390 file-at-launch
  checks, including 800×600 layout, multiple windows, last-document prompts
  and reset. The synthetic pointer suite passed 25 checks and canvas tools
  passed 109 checks.
* Brush library, restart and removal passed 279 checks. Two generated KPP
  presets with different settings shared one display name. Filename selection
  loaded the correct preset in each case. Name-only ambiguity and a missing
  resource both produced unavailable tiles. Properties passed 29 production
  checks. Five global lock checks require a separately instrumented plugin.
* Layers passed 110 interaction, 66 lifecycle and 89 group checks. Production
  assertions inspect presentation and controls. The private controller flag
  remains covered by the instrumented test.
* Native document smoke compared 3,072 PNG pixels. The recovery harness passed
  365 checks across 12 phases including crash recovery, cancelled and failed
  saves, continued edits, clean save and restart. A separate run with
  `--pid-reuse` and another fresh output directory passed 58 checks across
  two containers with the same simulated crash and recovery process ID.
* The compact Export command handled cancellation, produced a matching
  512×384 PNG and displayed a native error on a read-only destination. All
  three paths preserved the modified state, original filename and pixels.
  Timed recovery updated the tooltip with no floating notification, retained
  the Modified title and left the manually saved KRA byte-for-byte intact.

## Remaining physical acceptance

Follow [the input acceptance checklist](acceptance.md) and ADI-25 for pen
pressure, eraser, capture across overlays, cancellation, real display scaling,
mixed-DPI movement, stock profile independence and an artist-led round trip.
The Xvfb measurements cannot establish real pen latency or compositor behavior.

## Layer timing

The sequential before/after runs used the extension at `108b22346e`
(SHA-256 `955664b82be09a297eba4c036d12c883e611f57ce028649d8fee217e254ac8d9`)
and the current module with the same backend, transform and action file.
Each test alternated six add/delete pairs on a fresh RGBA8 drawing with
256×256 painted patches. One-minute load averages at the start of each
size were 3.31 and 2.85 before, 3.36 and 4.10 after, on 12 logical CPUs.
The table gives median / nearest-rank p95 in ms. With six observations p95
is the slowest sample. The UI measurement ends at the first observed row
count change. Completion is elapsed time from the same click through the
subsequent native waitForDone call. Neither measures compositor presentation.

| Drawing and operation | UI before | UI after | Completion before | Completion after |
| --- | ---: | ---: | ---: | ---: |
| 1920×1080, 8 layers, add | 1420 / 1647 | 58 / 233 | 1422 / 1649 | 60 / 235 |
| 1920×1080, 8 layers, delete | 1310 / 2031 | 160 / 178 | 1311 / 2034 | 162 / 180 |
| 4096×2304, 32 layers, add | 1289 / 1874 | 117 / 167 | 1291 / 1876 | 119 / 168 |
| 4096×2304, 32 layers, delete | 1676 / 2078 | 531 / 615 | 1677 / 2080 | 533 / 617 |

Both runs preserved ordered layer IDs and projection hashes. Both exited 0
and logged 850 retained tiles. The warning originates in the tile store
destructor when tiles remain at teardown. It also appeared on smaller tests
(two tiles for shell continuity). Its cause remains unresolved. The larger
drawing still took over half a second for a typical deletion. Check this
case on the target device before closing ADI-43.

## Restart workflow

The compact New drawing, Save As, Save and Open commands ran through real
dialogs where required. Synthetic mouse events drew the strokes. The probe
created a hidden group with a painted guide and a separate ink layer via
PyKrita, changed ink opacity, then compared the recursive layer structure,
pixel hashes, sRGB profile and clean state after restart. Both mirror actions
and the horizontal lock restored. The saved mirror position survived a second
KRA save. Drawing, undo and redo worked on both sides of the restart.

With a second document open, the probe switched views, exported the active
drawing via PyKrita and compared all PNG pixels. The other drawing remained
unchanged. The separate export case exercised the compact dialog and errors.

## Follow-up on the floating toolbar build

Application revision `1ea13f9ab707680350f6c83d9918579fe6fdc8b1` used the
app-menu artifacts with SHA-256 prefixes `7b4c77fb7b89` (Skrita),
`08fd83fd99e7` (transform) and `4ecc67975793` (native UI). The Xvfb cases
ran individually via the runner's inside mode with disposable copies of a
warmed resource cache. To repeat with fresh profiles, run

```sh
python3 devtools/skrita/verify-sprint.py /tmp/skrita-follow-up \
  --cases formats scale150 scale200 speed
```

- The shell passed 456 checks at each of 150% and 200%, including actual
  Qt device pixel ratio, 800×600 logical layout, toolbar movement, close,
  restore and restart. Each run used one virtual screen.
- Native batch export and reopen preserved all projected pixels of an opaque
  two-layer sample in KRA, ORA, PSD, TIFF, PNG, BMP and WebP. JPEG mean
  absolute byte error was 0.35 on a 0–255 scale. The source stayed modified
  with its original filename, pixels and layer tree. KRA retained its profile.
  KRA and ORA retained both layers. PSD retained them and added a white
  Background for paper. New Drawing still had one transparent paint layer.
- Copies of grouped and CMYK PSD, JPEG, TIFF and WebP fixtures opened cleanly
  and stayed byte-identical. Typing green into the foreground field on the
  Euroscale Coated v2 document produced a green canvas colour without marking
  the image modified. This does not cover sampler settings or print accuracy.
- The recovery runner above passed 365 checks in 12 phases. A second run
  with a fresh output path and `--pid-reuse` passed 58 checks across two
  containers. Cancellation preserved the recovery bytes and successful save
  cleared stale recovery data.
- A separate, temporary headless Weston probe injected Qt pen events. It
  moved, closed and restored the toolbar, added and removed five layers,
  then verified pixel changes and undo/redo for each of 14 light dots.
  This bypasses the tablet hardware and compositor input path.
- Two six-pair runs on the 4096×2304 drawing gave row-change medians of
  111 and 109 ms for add, 546 and 757 ms for delete. The slowest delete
  was 951 ms. Both preserved layer order and pixels. The second run ran
  alone. The cause of intermittent delays during drawing remains unknown.
  Teardown still reported retained tiles (558 for formats, 850 for speed)
  and closing imports logged postponed connection warnings.

ADI-25 still requires real pen, touch, display movement and artist workflow
acceptance. ADI-46 tracks intermittent loss of input. ADI-48 tracks keyboard
channel adjustment and screen-reader access to individual lagoon commands.
