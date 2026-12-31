# Local container launcher

Build or load the `localhost/skrita-sprint1-ready` image first. Install Podman on the host and run under an X11 session or Xwayland with `DISPLAY`, a readable `XAUTHORITY` (or `~/.Xauthority`), and `/tmp/.X11-unix` available. The launcher passes the X11 socket and authorization file to the container; X11 access grants the application access to the display. It passes available `/dev/dri/renderD*` devices. No host GUI is launched during setup.

For UI-only changes against this prebuilt backend, run the following from the checkout. The build uses six workers by default (override with `SKRITA_JOBS`) and replaces the local plugin after successful linking. Changes to backend headers or libraries require rebuilding the matching backend image first.

```sh
devtools/skrita/build-container-plugin.sh
devtools/skrita/run-container.sh
```

The launcher requires a current plugin at `devtools/skrita/local/kritaskrita.so` and the matching `kritatooltransform.so` beside it. The build script produces both. Alternate builds may use absolute `SKRITA_PLUGIN` and `SKRITA_TRANSFORM_PLUGIN` paths. It always enables the Skrita workspace and mounts the checkout's action definitions. It stops if the plugin is missing, since the base image may contain an older interface. The local container runs without networking and with SELinux container labelling disabled to allow the X11 and development file mounts. Use a trusted local image and plugin.

For native document fixes, the launcher also mounts a matching `devtools/skrita/local/libkritaui.so.20.0.0` read-only when present. Set `SKRITA_UI_LIBRARY` to an absolute path to test a different build of that library. Only use trusted binaries compiled for the same image. Without either file the launcher uses the image's original native library, which lacks the recovery fix. The plugin build alone does not update document recovery. For the pinned Sprint 1 image, follow the [native recovery rebuild and verification steps](recovery.md#scoped-native-fix-and-repeatable-build), then publish the verified library from the same shell before launching.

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

The `skrita.desktop.in` file is a template, not an installed desktop entry. Replace `@LAUNCHER@` with the absolute launcher path, properly quoted and escaped according to the desktop-entry `Exec` specification, before installing it yourself. Desktop-opened files must also be in the configured artwork directory. If custom environment variables are needed, configure them in a wrapper or the desktop session.
