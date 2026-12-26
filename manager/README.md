# The no-root manager (io.github.sarahahzub.webosatl)

A webOS developer app that runs Android apps with the Android Translation Layer (ATL) on TVs in developer mode,
without root. It carries an unpacked ATL runtime in its own folder and a manager. The manager turns each Android app
into its own developer app `io.github.sarahahzub.webosatl.app.<package>`, with its real icon, an ATL WebOS badge and
a "Starting <app>" splash; all apps share the runtime.

- `build/`: build scripts and the manager's sources (`build/manager/`).
- `xdgshim/`: the Wayland proxy between ATL and LG's compositor (its own README).
- `../native/`: the TV helpers (atlvdec, atlcbe, atlfix32, atlimg, atlicon, atlglprobe).

## Manager source

`build/manager/nrmgr.py` handles the web server, app lifecycle and webOS services. The adjacent modules own these tasks.

| Module | Responsibility |
|---|---|
| `wrapper_ipk.py` | Stream the APK, resources, launcher and native helpers into one webOS package. |
| `jail_config.py` | Verify LG configuration files for the detected firmware and select tested versions. |
| `storage_files.py` | Verify copies and roll back interrupted moves in developer mode. |
| `tv_lights.py` | Interpret GPU probe output and app logs for the TV status indicators. |
| `manager_assets.py` | Assemble the web page and standalone app launcher from files in `assets/`. |

`build/stage-manager.sh` copies these modules and resources into the IPK. Add new modules there and run
`python3 manager/build/tests/test_assets.py` from the repository root to verify a staged import.

## How it works

- `rt/` is the 32-bit ATL runtime, unpacked from a runtime image (`../runtime-build/`). Its programs use the fixed
  prefix `/tmp/atlnr/atl`, which `rt/AppRun` links to `rt/atl` (`/tmp` is shared with the app jail and writable).
- `bin/run` (`build/manager/runelf.c`) starts `bin/run.sh` (`build/manager/run`), which starts `nrmgr.py` (the web
  page on port 8792, protected by the PIN shown on the TV) and `nrui` (the TV window).
- On the page (phone or PC, same network) you add apps (upload or link: .apk, .apks, .xapk, .apkm), change per-app
  settings, reinstall, move app data to USB and remove apps. Apps are installed with
  `luna-send-pub … appInstallService/dev/install`.
- At install the manager unpacks the native libraries and compiles the app's code (verify-only, plus the start code
  from the APK's baseline profile), so the first start does no extra disk work. The space check counts all of it.
- Each app's `bin/run` is `atlvdec` (`../native/README.md`). Started by webOS it runs the app's `bin/run.sh`
  (`build/manager/assets/launcher.sh`, assembled by `build/manager/manager_assets.py`): xdgshim, the hardware video helper, then ATL with the app's settings.
- GTK draws with the TV's GPU (`ATL_GL=lg`, GSK `ngl`). Hardware video goes to LG's video plane; GTK punches a real
  hole where a SurfaceView shows it (`XDGSHIM_HOLE=clear`).
- WebViews run on the TV's own web engine (`../native/atlcbe`, ATL's `android.webkit.CbeEngine`), for every app.
- Per-app settings: `<app>/run/settings.conf` (`DPAD=keys|mouse`, `SOFTCURSOR=0|1`, `HWDEC=0|1`, `SKIA=0|1` (the "Drawing" row: Skia instead of GTK for the app's own drawing, off by default), `ENV_<NAME>=`),
  written by the page, read by `run.sh`. `build/manager/app-env.conf`: per-package switches the runtime cannot detect
  (empty now).
- Logs per app in `<app>/run/` (`nr.log`, `app.log`, `shim.log`, `vdec.log`, `cbe/`; the last 3 runs are kept). The
  page's "Get report" packs them with a summary; the "Extra logging" switch turns on debug logs for every start until it is turned off.

## Bundles

`bundleapk.py` merges `.apks` (SAI / bundletool), `.xapk` (APKPure) and `.apkm` into one APK before the install: the
base APK plus the `armeabi-v7a` split's `lib/*.so` and `assets/` (`.so` stored uncompressed and 4096-aligned).
The manager installs one matching density split as `density.apk` alongside `app.apk`. ATL loads both resource
tables directly. The TV prefers xhdpi (320 dpi), then the nearest available density. Reinstall existing bundles
to add the split. Language splits still use base defaults. 64-bit-only bundles and `.aab` are refused
with a message. The merged APK is unsigned (ATL does not check signatures).

## Local app privacy

The manager creates the PIN and lockout files with mode 0600. On manager startup it updates recognized,
writable legacy launchers. Rebuild older apps whose launchers cannot be updated. On the next app start,
the app UID creates `run/private` with mode 0700 and moves Android data and home files inside it.
The WebView profile is also 0700. If migration fails, retain the original files and check ownership before retrying.

Some firmware resets permissions under `/media/developer` to 0777 during developer-mode startup.
ATL restores 0700 on app-owned private directories when that app next launches and publishes a new
0600 PIN when the manager starts. Data may be exposed between boot and launch. Restoring modes cannot
undo prior access or verify the integrity of stored files.

This limits direct file access by other app users. Shared code, ART caches, logs and writable parent
directories remain outside that protection. A developer app able to replace the launcher or shared runtime
could still compromise the app. Treat installed apps as trusted, even after migration.

## USB storage

A FAT32, exFAT or NTFS stick that webOS mounts itself (`/tmp/usb/<dev>/<part>`, plugged in after the TV started) can
hold an app's `app.apk` and its ART cache. LG's signed `build/jail_app.conf` + `.sig` (downloaded from
developer.lge.com, never edited) make the app jail mount the stick; every app carries the pair. The move copies,
verifies, switches and only then deletes the old copy, and leaves symlinks, so the app's paths don't change.
`run/private` and the runtime stay internal (they need symlinks and FIFOs these filesystems can't hold). A
reinstall or manager update moves the app home first; `run.sh` refuses to start on a missing drive.

## Build

```
cd build
./build.sh <runtime32 .sqfs> <version> <out dir>
```

Needs an aarch64 host with docker, squashfs-tools, libdeflate-tools (for a smaller package) and the Debian trixie armel
build container (`ATL32_CONTAINER`, default `atl32-build`, image from `../runtime-build/build/32/Dockerfile`). The script:

1. unpacks the runtime and removes WebKitGTK, Mesa, GStreamer and unused libraries; swaps in FFmpeg built from source
   (`../runtime-build/build/32/ffmpeg/`: decoders only, and a libavformat with the players' demuxers; `FFMPEG_LIBS=<dir>`
   takes an earlier build);
2. replaces `/tmp/atl32` with `/tmp/atlnr` (same length) in the runtime files, and makes them smaller (`slim.py`: ICU
   data nothing reads, the 64 KB gaps between library segments; `framework-res.apk` is aligned for mapping);
3. rebuilds the ART boot image for the new prefix (`bootimage.sh`) and installs `dex2oat-nr`;
4. relocates the unpacked runtime and installs the manager launcher from `AppRun.in` (`prepare_runtime.py`);
5. builds the native helpers, `xdgshim`, `nrui` and `bin/run`, and checks xdgshim against its pinned sha256;
6. bundles python3 (`tools/mkpy3.sh`; the TV's may be missing or too old) with the part of its stdlib that the
   manager's scripts reach, as a `.pyc` zip (`pyz.py`);
7. writes the licence notices (`mklicenses.py`) and packs the IPK (`mkipk.py`, `mkhelper.py`).

`needed.py` fails the build if a library a shipped ELF links against is missing. Builds share `/tmp/atlnr/atl` and
the container paths: run one at a time. Result: about 94 MB IPK, 205 MB installed.

## Tests

- `build/tests/page/`: the manager page in Chromium (Playwright) against a mock server: `upload.js` (file picker
  takes .apk/.apks/.xapk/.apkm, refuses other files; no WebView row), `t.js` (Copy summary, also over plain http).
  `npm i playwright@1 && npx playwright install chromium`, then `python3 mock.py ../../manager/nrmgr.py & node upload.js`.
- `build/tests/test_report.py`: problem reports and the QR code (`python3 build/tests/test_report.py`).
- `build/tools/test_logtrim.sh`: the log trim of `run.sh` (run with busybox sh).

## Installing on a TV

Install the IPK with Dev Manager or `luna-send-pub -i luna://com.webos.appInstallService/dev/install
'{"id":"io.github.sarahahzub.webosatl","ipkUrl":"<path>","subscribe":true}'`. Keep the IPK on `/home` or a
download folder, not in the TV's small `/tmp`. webOS's installer needs the installed size minus the size already
installed. After a manager update, use Reinstall on each app's card so it gets the new launcher.

Package IDs: the manager `io.github.sarahahzub.webosatl`, its marker service `io.github.sarahahzub.webosatl.service`,
the uninstall-cleanup helper `io.github.sarahahzub.webosatl.clean` and the apps `io.github.sarahahzub.webosatl.app.*`.

## Limits without root

The manager has to stay open while it installs (webOS stops developer apps that are not in front); no closing of
LG's preloaded apps for memory; no boot hook; the runtime is unpacked (no squashfs mount); an app that goes Home is
closed after 3 s (`XDGSHIM_HOME_CLOSE`), because nothing tells it to pause.
