# Local container launcher

Build or load the `localhost/skrita-sprint1-ready` image first. Install Podman on the host and run under an X11 session or Xwayland with `DISPLAY`, a readable `XAUTHORITY` (or `~/.Xauthority`), and `/tmp/.X11-unix` available. The launcher passes the X11 socket and authorization file to the container; X11 access grants the application access to the display. It passes available `/dev/dri/renderD*` devices. No host GUI is launched during setup.

For UI-only changes against this prebuilt backend, run the following from the checkout. The build uses six workers by default (override with `SKRITA_JOBS`) and replaces the local plugin after successful linking. Changes to backend headers or libraries require rebuilding the matching backend image first.

```sh
devtools/skrita/build-container-plugin.sh
devtools/skrita/run-container.sh
```

The launcher requires a current plugin at `devtools/skrita/local/kritaskrita.so` and the matching `kritatooltransform.so` beside it. The build script produces both. Alternate builds may use absolute `SKRITA_PLUGIN` and `SKRITA_TRANSFORM_PLUGIN` paths. It always enables the Skrita workspace and mounts the checkout's action definitions. It stops if the plugin is missing, since the base image may contain an older interface. The local container runs without networking and with SELinux container labelling disabled to allow the X11 and development file mounts. Use a trusted local image and plugin.

For native document fixes, the launcher requires a matching `devtools/skrita/local/libkritaui.so.20.0.0` and mounts it read-only. Set `SKRITA_UI_LIBRARY` to an absolute path to test a different build of that library. Only use trusted binaries compiled for the same image. The launcher stops if the override is missing because the original image lacks the recovery fix. The plugin build alone does not update document recovery. For the pinned Sprint 1 image, follow the [native recovery rebuild and verification steps](recovery.md#scoped-native-fix-and-repeatable-build), then publish the verified library from the same shell before launching.

```sh
mkdir -p devtools/skrita/local
install -m 644 "$native_out/libkritaui.so.20.0.0" devtools/skrita/local/libkritaui.so.20.0.0.new
mv devtools/skrita/local/libkritaui.so.20.0.0.new devtools/skrita/local/libkritaui.so.20.0.0
```

By default, persistent host directories are `${XDG_DATA_HOME:-$HOME/.local/share}/skrita-container/profile` and `${XDG_DATA_HOME:-$HOME/.local/share}/skrita-container/artwork`. Override them with absolute `SKRITA_PROFILE` and `SKRITA_ARTWORK` paths. Use dedicated directories; the launcher creates them but does not migrate or copy existing data. The existing isolated launcher runs inside the container with `/opt/skrita` and the mounted profile. Host home is not mounted wholesale.

Copy any artwork you wish to open into the host artwork directory yourself. File arguments must refer to existing files within that directory, including files in subdirectories. They are mapped to `/skrita/artwork` inside the container; paths outside it are rejected. Saves in that directory persist on the host. For example:

```sh
SKRITA_ARTWORK="$HOME/Pictures/Skrita" devtools/skrita/run-container.sh "$HOME/Pictures/Skrita/my drawing.kra"
```

## Desktop entry

After building both plugins and installing the corrected native library, run
`python3 devtools/skrita/install-desktop.py` from the checkout. The installer
requires `desktop-file-validate`. It writes the Skrita icon and desktop entry
under the current user's XDG data directory. The entry runs this checkout's
absolute launcher path. Repeat installation after moving the checkout.
It registers support for KRA files and leaves the user's default application
choice alone. Desktop-opened files must be inside the configured artwork
directory. Set any custom paths in the desktop session environment.

For an isolated install check, set `XDG_DATA_HOME` to a fresh temporary
directory when invoking the installer. This validates the entry without
opening a window. A physical desktop launch and relaunch still need a user
session. The container launcher uses X11 or Xwayland.

## Offline regression checks

Run `python3 devtools/skrita/verify-sprint.py /tmp/skrita-results` with a
new output directory. Use `--modules /absolute/path` to test a separate build
containing both modules. The fixed native library is read from
`devtools/skrita/local`. Use `--cases workflow speed` to select specific
checks. Each case uses a new network-disabled container and private Xvfb
or offscreen Qt. No host display sockets or existing artwork are mounted.
The manifest captures the revision, source and binary hashes, image ID and
exit codes. Run against a stable checkout. A changed input fails verification.
Keep result directories private because they contain temporary profiles.

The workflow case drives New, Save As, Save and Open through the compact
menu, sends synthetic mouse strokes and checks native undo/redo across two
processes. It uses PyKrita for layer setup and active-document export. The
export case drives the compact PNG dialog, cancellation and failure. See the
[Sprint 1 verification report](sprint-1-verification.md) for measurements
and physical acceptance limits. The production Properties probe excludes global lock injection,
which needs the instrumented module documented in [brush-properties.md](brush-properties.md).
The production layer probe checks visible Skrita controls and presentation.
The instrumented test still checks the controller's private active flag.

Run [the crash recovery harness](recovery.md) separately with the same module
and native library paths. Keep the matching transform plugin next to the
Skrita module so the harness mounts it as well.
