# ADI-21: unchanged native Linux baseline

## Scope and baseline

Attempt date: 2026-12-31. Source baseline: `0c67fde3218448bdab65f6566a0b2af9250b2ad1`, branch `sprint-1`. The working tree was clean at the start. No upstream C++/CMake/UI source was changed for this task. The default build is Krita **5.4.0-prealpha**, Qt 5; Qt 6 is a separate opt-in baseline (6.1.0-prealpha), not a dependency fallback.

Host: Bazzite 45 (Fedora Silverblue derivative), x86_64. `gcc` and rootless Podman are present; `cmake`, `ninja`, `g++`, and `krita` are absent from PATH. No existing containers/images were available at the start. No host packages were installed. User-owned Ubuntu 24.04 containers were created (initial probe `skrita-adi21-build`, final running build `skrita-adi21-compile`) with a read-only source mount, without display, Wayland, D-Bus, GPU or input device mounts.

## Reproduce the native dependency probe

`devtools/skrita/Containerfile` records the image digest and exact requested package set. The selected image ID is `6226d003cc97b3276d3822186efd8a17356b0c186e7210dd1fd8fc71d2ec1969`; its registry digest is pinned in the Containerfile. Apt indexes are mutable: this is a repeatable dependency probe, **not a claim of a bit-for-bit reproducible successful build**. Preserve the package manifest and logs when extending it.

From the repository root:

```bash
podman build -f devtools/skrita/Containerfile -t localhost/skrita-native-probe .
mkdir -p devtools/skrita/local/container
podman run --name skrita-native-probe --security-opt label=disable \
  -v "$PWD:/src:ro" \
  -v "$PWD/devtools/skrita/local/container:/work:Z" \
  localhost/skrita-native-probe
```

The command disables SELinux container labeling rather than relabeling the shared checkout; the source mount remains read-only. The first `/var/home/...` bind mount appeared empty inside the container. The successful source-mount retry used `"$PWD:/src:ro"` with `--security-opt label=disable`, an internal `/build` directory and `/opt/skrita` install prefix. A dependency install followed by the commands below ran inside the container:

```bash
cmake -S /src -B /build -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_INSTALL_PREFIX=/opt/skrita \
  -DBUILD_TESTING=OFF -DBUILD_WITH_QT6=OFF
cmake --build /build --parallel 2
cmake --install /build
```

For an already provisioned native Linux environment:

```bash
devtools/skrita/build-native.sh
# Optional absolute output root and bounded build concurrency:
SKRITA_BUILD_ROOT=/absolute/private/build-root SKRITA_JOBS=2 devtools/skrita/build-native.sh
```

This configures out of tree, builds and installs only on success, and leaves the source unchanged. Default output is ignored under `devtools/skrita/local/`. Do not mix host and container output trees or launch container-linked executables directly on the host: run in the same runtime environment.

## Dependencies

The CMake files in this checkout are the authority. Required core dependencies include CMake >=3.19, C++17 compiler, ECM >=5.91, Qt >=5.15 (Core, Gui, Widgets, Xml, Network, PrintSupport, Svg, Test, Concurrent, Sql; X11Extras on Linux), KF5 Config/WidgetsAddons/Completion/CoreAddons/GuiAddons/I18n/ItemViews, X11/Xinput, PNG >=1.6, Boost >=1.69, Immer, Zug, Lager, zlib, Eigen >=3.3, Exiv2 >=0.16, LCMS2 >=2.4, Freetype >=2.11, HarfBuzz >=4.0 for Qt5, Fontconfig >=2.13.1, libunibreak >=5.0 and FriBidi >=1.0.6 (vendored raqm). SIMD support additionally probes xsimd. Optional codecs, Python/SIP/PyQt, OpenColorIO, MLT, MyPaint, KSeExpr and other features must be assessed from CMake's feature summary before calling this a distribution build. Missing optional dependencies can remove user-visible capabilities.

The distro package recipe intentionally records what was actually tried. It must not be represented as a complete SDK until configure succeeds. `3rdparty/README.md` points to KDE's separate `packaging/krita-deps-management` repository; `build-tools/docker/README.md` points to `dkazakov/krita-docker-env`. For dependency versions not supplied by the distro, use a pinned revision of those upstream recipes in a user-owned SDK prefix and pass that prefix to CMake. Do not modify Krita source or lower dependency requirements to make the baseline pass.

## Private development launcher

```bash
# Native installed build, no visible window for this smoke command:
QT_QPA_PLATFORM=offscreen timeout 30s devtools/skrita/launch.sh --version
# Override only with absolute paths:
SKRITA_PREFIX=/absolute/install SKRITA_PROFILE=/absolute/private/profile \
  QT_QPA_PLATFORM=offscreen timeout 30s devtools/skrita/launch.sh --help
```

The launcher only executes `bin/krita` inside the explicit install prefix; it never falls back to a stock binary on PATH. It creates a private HOME, XDG config/data/cache/state/runtime directories, temporary directory and writable resource directory. The resource path is supplied with upstream's `--resource-location`; caller overrides are rejected. It resets XDG system config/data search paths and Qt plugin/library search paths, and clears inherited upstream extra resource/test-prefix overrides. Read-only installed resources come from the private prefix. Stock user brushes/configuration are neither copied nor migrated.

Private HOME matters beyond file placement: `krita/main.cc` builds its single-instance key from `QStandardPaths::HomeLocation` (`Krita5` plus escaped HOME). Different profile homes therefore address different instance keys from stock Krita. Repeated launches using the same profile retain upstream's normal single-instance behavior. Distinct profiles are needed for independent development instances. Use a fresh dedicated directory, never point the profile at an existing stock profile. This is application profile isolation, not an OS security sandbox; opening an explicit file still accesses that file.

Qt's compiled-in system plugin path remains available for distro Qt platform plugins. A successful installed-build smoke must check that the intended Krita plugins/resources load; the mock test cannot establish ABI compatibility or real startup behavior. When running headlessly, always select `QT_QPA_PLATFORM=offscreen` and bound the command with `timeout`; do not mount a display socket. A later graphical run should be explicitly requested and tested separately.

## Headless smoke results

- `bash -n devtools/skrita/launch.sh devtools/skrita/build-native.sh`: passed.
- `python3 devtools/skrita/test-launcher.py`: passed. A temporary mock executable verifies HOME/XDG/resource/runtime isolation, removal of inherited resource/plugin overrides, paths and arguments with spaces, resource-override refusal, and missing-build failure. A stock sentinel configuration remains unchanged. No Krita window is created by this test.
- Real compiled binary `--version`, `--help`, resource database initialization, file round-trip and real concurrent-instance checks: pending a successful native build. No runtime success is claimed. Compilation is running; installation has not yet completed.

## Observed build result

**2026-12-31 16:31:03 UTC: native compile is running in `skrita-adi21-compile`, two Ninja workers, 23/3560 steps observed.** Configure and generation succeeded; compilation and installation are not yet complete. No GUI process was launched. All tracked source files remained unchanged when compilation began; another agent's untracked `plugins/extensions/skrita/` work was present but was not registered in upstream CMake targets.

The progression and retained evidence are:

| Attempt | Result | Evidence in `devtools/skrita/evidence/` |
| --- | --- | --- |
| Distro core SDK | Configure failed: missing Immer | `configure.log`, `ubuntu-24.04-packages.tsv` |
| Added Immer/Zug/Lager and codec/Qt dependencies | Configure failed: missing required FriBidi | `configure-expanded.log`, `ubuntu-24.04-expanded-packages.tsv` |
| Added FriBidi | Configure passed; generation failed on missing QuickControls2 imported targets | `configure-native.log`, `ubuntu-24.04-native-packages.tsv` |
| Added `qtquickcontrols2-5-dev` | Configure and generation passed; compile running | `configure-final.log`, `ubuntu-24.04-final-packages.tsv`, `compile-progress.log` |

QuickControls2 is labeled optional by upstream's feature summary, but this checkout links to it unconditionally in QML components, text properties and SVG text targets. Installing its development package resolves generation without source changes. The Containerfile now includes every package added in these attempts. The final package manifest records the actual versions.

The successful configuration uses GCC 13.3.0, CMake 3.28.3, Qt 5.15.13, KF5 5.115, Boost 1.83, xsimd 12.1.1, HarfBuzz 8.3, libunibreak 5.1 and FriBidi 1.0.13. Optional dependencies still absent: libjpeg-turbo's turbojpeg API, GIF, SIP, MLT7 and KF5KDcraw. Consequently Python bindings, MLT audio and RAW support are not established, and codec capabilities differ from a release SDK. Several upstream Qt patch checks fail against distro Qt; the complete feature summary is retained in `configure-final.log`. This is an unchanged-source developer baseline, not a feature-equivalent release package.

The final build runs this chain inside the retained container:

```bash
cmake -S /src -B /build -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_INSTALL_PREFIX=/opt/skrita \
  -DBUILD_TESTING=OFF -DBUILD_WITH_QT6=OFF > /configure.log 2>&1 &&
cmake --build /build --parallel 2 > /compile.log 2>&1 &&
cmake --install /build > /install.log 2>&1
```

Each failure prevents subsequent stages. The actual compiler log lives inside the container; the checked-in progress log is only a timestamped handoff snapshot. Inspect without opening windows:

```bash
podman inspect skrita-adi21-compile --format '{{.State.Status}} {{.State.ExitCode}}'
podman exec skrita-adi21-compile tail -30 /compile.log
# Works for running or exited containers:
podman cp skrita-adi21-compile:/compile.log /tmp/skrita-compile.log
podman cp skrita-adi21-compile:/install.log /tmp/skrita-install.log
```

If the chain fails, inspect the retained container and logs before restarting; `podman start -a skrita-adi21-compile` repeats the dependency/configure/build/install chain and reuses its incremental build. Do not delete the container while it is running. Retained local SDK images are `localhost/skrita-adi21-sdk`, `localhost/skrita-adi21-expanded-sdk` and `localhost/skrita-adi21-native-sdk`; the latter contains the SDK through FriBidi, while the final container adds QuickControls2. No automatic cleanup removes evidence.

After successful installation, the container will exit. Start it again if needed and run a bounded headless version smoke inside that same runtime (never execute its binaries directly on Bazzite):

```bash
podman start skrita-adi21-compile
podman exec skrita-adi21-compile env \
  SKRITA_PREFIX=/opt/skrita SKRITA_PROFILE=/skrita-profile \
  QT_QPA_PLATFORM=offscreen timeout 30s /src/devtools/skrita/launch.sh --version
```

The launcher supports the observed `/opt/skrita/lib/x86_64-linux-gnu` library/plugin/QML paths as well as `lib` and `lib64`. A completed binary smoke, resource initialization/file round-trip and real independent-instance check remain the next acceptance steps. An exited container with a nonzero code requires resolving the logged failure first; do not treat a progress snapshot as a successful build.


## SIP SDK follow-up (after the active compile)

A separate throwaway container, `skrita-adi21-sip-probe`, was created from
`localhost/skrita-adi21-native-sdk` (`d4d8a27d65f9`) with the checkout mounted
read-only. Adding `qtquickcontrols2-5-dev`, `sip-tools`, `python3-sipbuild` and
`python3-pyqtbuild` makes unchanged-source CMake configuration and Ninja generation
succeed with SIP 6.8.3 (ABI 12.8). Ninja now contains `kritarunner`,
`python_module_PyKrita_krita`, and the SIP wrapper source custom command.
The Containerfile includes those packages. Running the extracted SIP custom
command directly also succeeded (exit 0, “The project bindings are ready for
build.”), producing these nonempty outputs under
`/build/plugins/extensions/pykrita/sip/_tmp/`:

- `krita/sipkritapart0.cpp`: 1,460,729 bytes
- `krita/sipAPIkrita.h`: 93,583 bytes
- `krita/krita_complete.pyi`: 56,321 bytes
- `sip.h`: 57,191 bytes

SIP emitted deprecation warnings for ABI 12.8 and older metadata/directives;
these did not prevent generation with the tested SIP 6.8.3 packages. The probe
container was stopped after verification, retaining its logs and generated files.
Installed versions in the probe:

| Package | Version |
| --- | --- |
| sip-tools / python3-sipbuild | 6.8.3+dfsg-1 |
| python3-pyqtbuild | 1.15.4+dfsg-1 |
| python3-pyqt5.sip (existing runtime dependency) | 12.13.0-1build3 |
| pyqt5-dev (existing binding definitions) | 5.15.10+dfsg-1build6 |
| qtquickcontrols2-5-dev | 5.15.13+dfsg-1 |

Probe evidence is inside that disposable container: `/apt.log`, `/configure.log`,
`/sip-generation-only.log`, `/sip-command.sh`, and `/build/build.ninja`. Copy it
out before removing the probe. No runner executable, linked Python extension,
import test or runtime success is claimed by configuration alone.

Do not target the SIP `.cpp` output directly with Ninja just to test generation:
its upstream graph pulls in C++ prerequisites. In the probe this began a small
number of compile steps and was stopped immediately; it did not complete a second
build. Instead, extract and run only the final custom command (review the command
before execution):

```bash
# Start only the disposable probe if it has been stopped.
podman start skrita-adi21-sip-probe
podman exec skrita-adi21-sip-probe bash -lc '
  ninja -C /build -t commands plugins/extensions/pykrita/sip/_tmp/krita/sipkritapart0.cpp | tail -1 > /sip-command.sh
  cat /sip-command.sh
  timeout 180s bash /sip-command.sh > /sip-generation-only.log 2>&1
  test -s /build/plugins/extensions/pykrita/sip/_tmp/krita/sipkritapart0.cpp
  test -s /build/plugins/extensions/pykrita/sip/_tmp/krita/krita_complete.pyi
'
```

The running `skrita-adi21-compile` container was not modified, stopped or restarted
for this probe. To enable SIP incrementally **only after its original build and
install chain exits successfully**, preserve its filesystem as a new SDK image
and run the follow-up in a different container. This retains `/build` and its
object files and leaves the original container intact. Do not run the earlier
`podman start skrita-adi21-compile` examples for this upgrade: its original command
repeats the old build chain. The following commands have not been executed:

```bash
# Run from the checkout root. Refuses a running or failed original build.
test "$(podman inspect skrita-adi21-compile --format '{{.State.Status}} {{.State.ExitCode}}')" = 'exited 0' || exit 1
podman commit skrita-adi21-compile localhost/skrita-adi21-postcompile-sdk
podman run --name skrita-adi21-sip-incremental --security-opt label=disable \
  -v "$PWD:/src:ro" \
  localhost/skrita-adi21-postcompile-sdk bash -lc '
    set -e
    apt-get update > /sip-upgrade-apt.log 2>&1
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      qtquickcontrols2-5-dev sip-tools python3-sipbuild python3-pyqtbuild >> /sip-upgrade-apt.log 2>&1
    dpkg-query -W > /sip-upgrade-packages.tsv
    cmake -S /src -B /build -G Ninja \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_INSTALL_PREFIX=/opt/skrita \
      -DBUILD_TESTING=OFF -DBUILD_WITH_QT6=OFF > /sip-upgrade-configure.log 2>&1
    ninja -C /build -t query kritarunner
    ninja -C /build -t query python_module_PyKrita_krita
    cmake --build /build --parallel 2 > /sip-upgrade-compile.log 2>&1
    cmake --install /build > /sip-upgrade-install.log 2>&1
  '
```

SIP-enabled compilation can add dependencies and invalidate some prior outputs;
it has not been verified yet. After successful installation, verify bounded
headless runner startup and an actual `PyKrita.krita` import in the same container
runtime before claiming Python support. Other previously reported optional SDK
gaps (turbojpeg API, GIF, MLT7, KF5KDcraw and distro Qt patch checks) remain.

## Upstream strategy

Keep this first milestone as a reproducible unchanged native baseline and maintain fork-specific launch/build tooling separately from upstream application behavior. Pin upstream source and dependency SDK revisions together, retain CMake feature summaries/package manifests, and re-run headless smoke tests before rebasing. Introduce UX/branding changes only after this baseline builds and record those changes separately. Do not rename upstream CMake targets or shared libraries just to isolate user state.

The local upstream README currently states an AI-development moratorium through October 2027. Treat AI-assisted fork work as private fork work; do not submit it upstream contrary to that policy. Future upstream submissions need to follow the policy then in effect. Dependency/build bugs should first be reproduced against unchanged upstream using its supported SDK before proposing a narrowly scoped fix.

## Completed native build and runtime checks

The six-worker incremental build completed, installed Krita 5.4.0-prealpha and
built the Skrita workspace module. The runtime image also requires
libqt5sql5-sqlite and the Qt Quick runtime modules listed in the Containerfile.
The launcher includes the prefix share directory followed by /usr/local/share
and /usr/share so Qt can read system MIME definitions. HOME, writable XDG paths
and the resource cache remain private.

The compiled native document test passed a three-layer KRA round trip and
all 3,072 expected PNG pixels. The input harness passed 25 assertions.
After startup, overlay stacking and picker lifetime corrections, the full
workspace passed 107 integrated Xvfb assertions and 9 empty-launch assertions.
Both lifecycle runs exited normally. The verified module was opened on the
user's display in a fresh tablet profile. Physical tablet feel and the full
drawing workflow remain pending user validation.

The Qt offscreen platform crashed during full application startup in this
environment. The document-service checks use offscreen successfully. Full
window checks use Xvfb, and the tablet session uses X11 through Xwayland.
A scripted QApplication.quit() with open documents crashes with the workspace
both enabled and disabled. Native UI closure passed the revised suite.
See workspace.md and visual-corrections.md for runtime evidence and limits.
