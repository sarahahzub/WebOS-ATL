# xdgshim

The Wayland proxy between an ATL app (GTK 4, xdg_shell) and LG's compositor (LSM: wl_shell + webOS protocols). It
also draws the remote's soft cursor, cuts the hardware-video hole, turns D-pad keys into a pointer, bridges the LG
on-screen keyboard, owns the surface group the web engine's window joins, and takes test keys from a FIFO.

## Build and checks

- `build.sh [OUT]`: static armel (soft-float EABI5) binary for every TV ATL WebOS supports; prints its sha256.
  `../build/build.sh` builds it in the `atl32-build` container and requires sha256
  `ead6248d08fb98db39837dd67f1ccf548667968c2c0a7430ac645b3053ea9173`: a source or toolchain change must update that
  pin after testing.
- `lint.sh`: clang-format, gcc `-Wall -Wextra -Wshadow`, gcc `-fanalyzer`, cppcheck (zero findings) and a lizard
  complexity report.

## Files

| file | what |
|---|---|
| `xdgshim.h` | shared types, the per-feature state structs, prototypes |
| `protocol.h` | opcode and event names per Wayland interface, key codes |
| `main.c` | settings from the environment (`cfg`), listening socket, one process per client |
| `proxy.c` | reading and forwarding both directions, `on_request` / `on_event` (xdg_shell → wl_shell rewrite) |
| `wire.c` | sending bytes with fds, message builder, object type table |
| `cursor.c` | soft cursor drawn into the app's frame (`sc`) |
| `pointer.c` | D-pad as pointer or keys, LG pointer relay (`ptr`) |
| `video.c` | hardware-video hole and region export (`vid`) |
| `textinput.c` | LG on-screen keyboard bridge, test-key FIFO (`ime`) |
| `group.c` | the webOS surface group for the web engine window (`grp`) |

State is one struct per feature; the connection ends `cli` / `srv` are globals. `wl` has no initializer on purpose:
its id tables are 3.4 MB and must stay in `.bss` (an initialized struct goes into `.data`, a 4 MB binary).

## Environment

| variable | effect |
|---|---|
| `XDGSHIM_APPID` | the webOS app id the windows belong to |
| `XDGSHIM_W`, `XDGSHIM_H` | window size (1920x1080) |
| `XDGSHIM_DPAD` | `mouse` (default): arrows move a pointer; `keys`: arrows pass as keys. RED toggles |
| `XDGSHIM_SOFTCURSOR=0` | no soft cursor |
| `XDGSHIM_HOVER=0` | the app sees the pointer only during a click |
| `XDGSHIM_TEXTINPUT=0` | no on-screen keyboard bridge |
| `XDGSHIM_TI=<prefix>` | `<prefix>.in` FIFO: phone typing and test keys (`k <evdev code> <1\|0>`); `<prefix>.state` |
| `XDGSHIM_EXPORT=<file>`, `XDGSHIM_EXPORT_TYPE` | export the window as a webOS video element, its id to `<file>` |
| `XDGSHIM_HOLE` | `clear`: GTK punched the hole, pass pixels through; `rect`: the whole video rect transparent |
| `XDGSHIM_NOHOLE=1`, `XDGSHIM_NOUNMUTE=1`, `XDGSHIM_NOOPAQUE=1`, `XDGSHIM_DIM` | video-hole details (no hole; keep "mute"; drop opaque regions; alpha behind an overlay) |
| `XDGSHIM_IMPORT`, `XDGSHIM_IMPORT_SURFACE`, `XDGSHIM_PUNCH_CTX` | import another element's video (punch-through) |
| `XDGSHIM_GROUP=<name>` | own a surface group `<name>` with layer `webview` (the web engine's window) |
| `XDGSHIM_SHOWN=<file>` | written when the window is first on screen (the engine shows its window after it) |
| `XDGSHIM_HOLD=<file>` | while it is there a web page of the app is in front (webOS 3): not Home; `raise` in it brings the window back |
| `XDGSHIM_HOME_CLOSE=<s>` | close an app whose window stays minimized (Home) for `<s>` seconds (3; 0 = never) |
| `XDGSHIM_DIALOG_TYPE` | window type for toplevels after the first |
| `XDGSHIM_NODDM=1`, `XDGSHIM_SUBSURF=0` | never fake `wl_data_device_manager`; no buffers for subsurfaces |
| `XDGSHIM_RELAY` | FIFO for webOS cursor moves |
| `XDGSHIM_SCROLL`, `XDGSHIM_CLEAR=1`, `XDGSHIM_ALPHA=1`, `XDGSHIM_ALPHA_XY`, `XDGSHIM_DEBUG=1` | scrolling step; tests and debug logging |

## Behaviour worth knowing

- **Close on Home:** webOS minimizes the window on Home and tells the Android app nothing, so it kept playing; after
  `XDGSHIM_HOME_CLOSE` seconds xdgshim sends `xdg_toplevel.close`, and exits 10 s later if the app is still there.
- **Frame copies on demand:** the soft cursor and a video hole need a copy of every frame (two buffers, about 12 MB
  PSS at 1080p). They exist only in pointer mode, with a video hole (not with `HOLE=clear`), during its 2 s key
  grace, or with `XDGSHIM_CLEAR`; otherwise frames go straight to the compositor.
- **Keyboard in focus mode:** OK counts as the click that opens LG's keyboard on a field that just took the focus.
- **webOS 4:** its compositor has no `wl_webos_foreign`, no `wl_subcompositor` and no `wl_data_device_manager`.
  GTK binds `wl_seat` only after seeing the last, so xdgshim advertises a stub `wl_data_device_manager` (no
  clipboard, keys and pointer work) and fills each swallowed new id with a dummy `create_region`, because
  libwayland-server only accepts dense new ids. Fds ride with the message whose signature declares them.
