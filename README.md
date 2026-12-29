<p align="center">
  <img src="manager/build/manager/art/icon512.png" width="128" height="128" alt="ATL WebOS icon">
</p>

<h1 align="center">ATL WebOS</h1>

<p align="center">
  <b>Android apps on LG webOS TVs</b><br>
  No root&nbsp;&nbsp;•&nbsp;&nbsp;No emulator&nbsp;&nbsp;•&nbsp;&nbsp;No Android VM
</p>

<p align="center">
  <a href="https://github.com/sarahahzub/WebOS-ATL/releases/latest"><img src="https://img.shields.io/github/v/release/sarahahzub/WebOS-ATL?label=release" alt="latest release"></a>
  <a href="https://github.com/sarahahzub/WebOS-ATL/releases"><img src="https://img.shields.io/github/v/release/sarahahzub/WebOS-ATL?include_prereleases&label=latest%20build" alt="latest build"></a>
  <a href="https://github.com/sarahahzub/WebOS-ATL/releases"><img src="https://img.shields.io/github/downloads/sarahahzub/WebOS-ATL/total" alt="downloads"></a>
  <a href="https://github.com/sarahahzub/WebOS-ATL/actions/workflows/build.yml"><img src="https://img.shields.io/github/actions/workflow/status/sarahahzub/WebOS-ATL/build.yml?label=build" alt="build status"></a>
  <a href="https://github.com/sarahahzub/WebOS-ATL/issues"><img src="https://img.shields.io/github/issues/sarahahzub/WebOS-ATL" alt="open issues"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/sarahahzub/WebOS-ATL" alt="licence"></a>
</p>

<p align="center">
  <img src="assets/banner.png" alt="ATL WebOS on a TV: the manager screen and Android apps running">
</p>

ATL WebOS brings [Android Translation Layer](https://gitlab.com/android_translation_layer) (ATL) to LG TVs. ATL runs
an app's Java code on ART and maps the Android APIs onto GTK and Wayland, so an Android app runs as a normal Linux
program on the TV. The manager app installs in LG's Developer Mode. Every Android app you add becomes its own webOS
app, with its real icon in the TV's app list.

> [!NOTE]
> ATL WebOS is stable enough for daily use, but not every app works and some still have glitches. See
> [App compatibility](#app-compatibility) and [Known issues](#known-issues) before you start.

## Contents

- [Features](#features)
- [App compatibility](#app-compatibility)
- [Install](#install)
- [Using Android apps](#using-android-apps)
- [Per-app settings](#per-app-settings)
- [Known issues](#known-issues)
- [Roadmap](#roadmap)
- [Building from source](#building-from-source)
- [Project layout](#project-layout)
- [Contributing](#contributing)
- [Licences](#licences)

## Features

**No root needed**
- Installs in LG's Developer Mode like any developer app. No Homebrew Channel, no rooting.
- Android apps run inside webOS's own app jail as an ordinary app user, not as root.

**Easy app install**
- Add apps from your phone or PC: open the address shown on the TV, enter the PIN, then upload a file, paste a
  download link or enter a Downloader code (the numbers used with the Downloader app on Fire TV and Android TV).
- The manager page only works while ATL WebOS is open on the TV. This is deliberate: nothing listens on your
  network while you are not using it, and nothing runs in the background to slow the TV down.
- Takes `.apk` files and the bundle formats `.apks` (SAI, bundletool), `.xapk` (APKPure) and `.apkm` (APKMirror);
  bundles are merged into one APK for you.
- Each app gets its own TV icon (with a small ATL WebOS badge) and a "Starting <app>" splash screen.
- Apps are compiled at install time, so the first start is not slowed down by extra work.

**Runs well on TV hardware**
- Skia, Android's own drawing engine, draws app screens (views and Jetpack Compose) on the TV's GPU, so colours,
  blend modes and layers look as they do on Android. GTK handles the windows, input and video.
- Video goes to LG's hardware video plane, the same path the TV's own apps use.
- WebViews (in-app web pages, logins, help pages) open in the TV's built-in web engine (Chromium 120 on
  webOS 10.3), in every app, with no per-app setup.
- Light on memory: there is no Android system running in the background, only the app's own process.

**Made for the remote**
- D-pad focus like Android TV: the arrows move between buttons and OK presses them.
- Pointer mode for phone-style apps: the Magic Remote points and clicks. The red key switches between the two.
- The LG on-screen keyboard opens in text fields.

**Storage and upkeep**
- Experimental: an app's files can move to a USB stick (FAT32, exFAT or NTFS) to save the TV's internal space.
- [Per-app settings](#per-app-settings) for the remote, video, drawing, startup and storage.
- "Get report" packs an app's logs into one file (with a QR code) for bug reports.
- Clean uninstall: when you remove the manager from the TV, all the Android apps it installed are removed with it
  automatically, within seconds, and so are their files on a USB drive. webOS has no uninstall hook for developer
  apps, so a small hidden helper app does this. It removes itself only when everything is gone: it tries again every hour
  until an app that could not be removed is gone, and for up to a week while the USB drive is not plugged in or cannot
  be read. After that week the manager's files can stay on the drive: they are all in its `webosatl` folder, which
  you can delete on a PC. Updating the manager never
  triggers it.

## App compatibility

**1043 sample apps were tested, and about 700 of them worked.** The sample covers streaming and video players,
music and radio, news and RSS readers, tools, education, religion and Android TV launchers, from Google Play,
F-Droid, IzzyOnDroid, APKPure and Aptoide.

> [!IMPORTANT]
> The app tests ran on TV twins: the TV's webOS system in containers on ARM servers, which is an emulated setup.
> Results on a real TV may vary. Hardware video, memory pressure and remote input in particular can behave
> differently on your TV.

On a real TV (LG 43UR7500, webOS 10.3.2) these were checked by hand: installing and reinstalling apps, bundle
upload, the start splash, WebViews, hardware video, and the clean uninstall (removing the manager removed its
4 apps and the helper about 1 second later). Other TV models and webOS 4
to 9 have not been tested on real hardware yet. Reports are welcome.

## Install

**You need:** an LG webOS TV with Developer Mode on, about 400 MB of free internal storage for the install (the
manager takes about 205 MB), and a phone or PC on the same network.

1. Turn on Developer Mode: install LG's **Developer Mode** app from the LG Content Store, sign in with an LG
   developer account and switch Dev Mode on (the TV restarts).
2. Install ATL WebOS, one of these ways:
   - download `io.github.sarahahzub.webosatl_<version>_arm.ipk` from the
     [latest release](https://github.com/sarahahzub/WebOS-ATL/releases/latest) and install it with
     [webOS Dev Manager](https://github.com/webosbrew/dev-manager-desktop) or `ares-install <file>`;
   - or, with Homebrew Channel, add this repository (Settings, extra repositories) to install it and get updates:
     ```
     https://raw.githubusercontent.com/sarahahzub/WebOS-ATL/main/webosbrew/apps.json
     ```
3. Open **ATL WebOS** on the TV. It shows a web address and a PIN. The PIN is new every time ATL WebOS starts, and a
   login lasts until it closes. The page is not encrypted.
4. On your phone or PC, open that address, enter the PIN and add an app (upload a file, paste a link or enter a
   Downloader code). Keep ATL WebOS open on the TV while it installs.
5. The app appears in the TV's app list. Open it like any other app.

> [!TIP]
> LG's Developer Mode session runs out after a while, and LG then removes developer apps. Extend the session from
> time to time in the Developer Mode app.

## Using Android apps

- **Arrows and OK** move the focus and press buttons. For phone-style apps, switch the app to pointer mode on its
  card in the manager (Movement), or press the **red key** while the app is open.
- **BACK** is Android's back button. Pressing **Home** closes the app after 3 seconds.
- **Text fields** open the LG on-screen keyboard.
- **After a manager update**, press Reinstall on each app's card so it gets the new launcher.
- **If an app misbehaves**, press "Get report" on its card and attach the file to your bug report.

## Per-app settings

Each app's card on the manager page has these settings. They apply the next time the app starts.

- **Movement:** **Focus** moves between buttons with the arrows, as on Android TV. **Cursor** moves a pointer, for
  phone-style apps. The red key switches between them while the app is open.
- **Cursor arrow** (Cursor only): shows or hides the arrow ATL draws.
- **Video:** **Hardware** plays video on the TV's own decoder. **Software** decodes on the CPU. Try it if a video
  doesn't play.
- **A/V pipeline** (Hardware only): **New** sends the app's sound into the TV's video player, so sound and picture
  stay in sync. **Old** plays the sound separately, as in older versions.
- **Drawing:** **Skia** draws the app with Android's own drawing engine, on the GPU when it can and on the CPU when
  it can't. Choosing Skia again retries the GPU after it failed. **Standard** is GTK's drawing. Try it if an app
  draws wrong.
- **Startup:** **Optimize** compiles more of the app ahead of time, for a faster start where the app supports it. It
  takes more storage and can use more memory. Close the app first and wait while the manager prepares it. **Normal**
  is the regular compilation. The default is Optimize on a TV with 2 GB of memory or more, else Normal.
- **CPU buffers:** **Low RAM** saves memory when the app draws on the CPU, but scrolling can be slower. **Auto** is
  the default.
- **4K video:** **On** lets the app play video above 1080p on the TV's decoder (Hardware only). It needs more memory:
  on a TV with little of it the app can stutter or close. Off by default.
- **Microphone:** **On** lets the app record from a microphone the TV has or that is plugged into it. Off by default.
- **USB devices (rooted TV):** **On** lets the app talk directly to USB devices plugged into the TV, except drives,
  hubs, keyboards and network or Bluetooth adapters. It needs a rooted TV with Homebrew Channel. Off by default.
- **Storage** (experimental): **USB** moves the app's APK and compiled code to a USB stick. The app then needs the
  stick to start. **Internal** moves them back.
- **Reinstall** builds the app again with the current manager (do it after a manager update). **Uninstall** removes
  the app and its data.
- **Extra logging** adds detail to the app's logs. Turn it on, make the problem happen, then tap **Get report**.

## Known issues

**Apps that don't work yet**
- **Most games.** 3D games and games built on engines such as Unity often fail to start or show a blank screen;
  the graphics support they need is not complete.
- **Flutter apps.** Many show a blank window, or draw but the focus never moves.
- **Apps that check their integrity, the device or their Google Play licence**, such as apps protected by PairIP, apps
  that check their licence with Google Play, or apps that need Google Play Integrity. They close or refuse to run, because ATL WebOS is not a certified Android device and merged bundles
  are not signed by the app's developer.
- **Apps that need Google Play services** (Google sign-in, push notifications), and most streaming apps with
  Widevine DRM.
- **64-bit-only apps.** The runtime is 32-bit, so apps that ship native code only for `arm64-v8a` don't run.

**Glitches in apps that work**
- Apps start slowly: a big app can take 10 to 30 seconds before its first screen shows (the "Starting <app>"
  splash stays up until then).
- Minor UI glitches in some apps: drawing, layout or animation details that differ from Android.
- The D-pad focus sometimes stops responding in an app: keys reach the app, but the focus does not move. Leaving and
  reopening the screen, or switching to pointer mode with the red key, usually fixes it.

**WebView limits**
- WebViews smaller than about 60% of the screen are not shown.
- One web-engine WebView per app.
- No `shouldInterceptRequest` and no custom request headers.

**Developer Mode limits**
- Keep the manager open while it installs: webOS stops developer apps that are not in front.
- No boot start and no closing of LG's preloaded apps to free memory (both need root).
- On a rooted TV with Homebrew Channel, a helper runs as root while an app is open (`native/atlvdec/rootd.c`): it opens
  game controllers and, if allowed, USB devices, and raises the speed. It installs nothing and ends with the app.
- An app that goes Home is closed after 3 seconds, because nothing tells it to pause.

## Roadmap

- **webOS 3 support.** webOS 3.x's installer skips files whose path needs a pax tar header (most of the manager and
  of each app), and apps stop before they reach the screen. webOS 3.9 also has an older C library (glibc 2.19),
  C++ runtime, Wayland compositor and sound server than anything ATL has been tested on.
- **Better USB support.** Today a USB drive holds only an app's APK and its compiled code (the ART cache). The app's
  data, its home folder and the shared runtime stay in the TV's internal storage, because FAT32, exFAT and NTFS can't
  hold the symlinks and FIFOs they need. A reinstall or a manager update also moves the app back from the drive first.
  The aim is to keep more of an app on the drive, and to keep it there through reinstalls and updates, so TVs with
  little free space can run more and bigger apps.

## Building from source

**With GitHub Actions** (fork this repository first):

1. **Actions → Build ATL WebOS**, on `main`, with a new version (`x.y.z`). It builds the 32-bit runtime from
   `runtime-build/` (a cold build takes a few hours; later builds reuse the caches), then the manager IPK, and puts
   both on the pre-release `v<version>`. To skip the runtime, give the name of an image already in the release
   `builds-2` (for example `atl32-compat29-47122343168.sqfs`).
2. Install the pre-release on a TV and test it.
3. **Actions → Publish update** with the same version: the release becomes the latest one and
   `webosbrew/apps.json` points at it, so Homebrew Channel offers it as an update.

Release notes come from the version's section in [CHANGES.md](CHANGES.md).

**By hand**, on an aarch64 Linux host with docker, squashfs-tools and the `atl32-build` container (from
`runtime-build/build/32/Dockerfile`):

1. Build the runtime image with `.github/workflows/atl-build32.yml`, or take one from the release `builds-2`.
2. Build the IPK:
   ```
   cd manager/build
   ./build.sh <runtime .sqfs> <version> <out dir>
   ```
   `build.sh` checks that xdgshim builds to its pinned binary and that no shipped program misses a library.

### Release 0.2.125

| File | Size | SHA-256 |
|---|---|---|
| `io.github.sarahahzub.webosatl_0.2.125_arm.ipk` | 113,559,696 B | `c7383d2ac441824c9a3d9a3eea0abf535d88209c0cc9b74adb14d8273741c107` |
| `atl32-compat29-47122343168.sqfs` (runtime) | 276,164,608 B | in its `.sha256` asset |

## Project layout

| Folder | Contents | Details |
|---|---|---|
| `manager/build/` | The manager: build scripts and sources (`nrmgr.py` web page and installer, `nrui.c` TV window, bundle, icon and report helpers) and page tests | [manager/README.md](manager/README.md) |
| `manager/xdgshim/` | Wayland proxy between ATL and LG's compositor: window, keys, pointer, video hole, keyboard, web engine window | [manager/xdgshim/README.md](manager/xdgshim/README.md) |
| `native/` | TV helpers: `atlvdec` (launcher and hardware video), `atlcbe` (WebViews on the TV's engine), `atlfix32.so`, `atlimg`, `atlglprobe` | [native/README.md](native/README.md) |
| `runtime-build/` | The 32-bit ATL runtime: GitHub Actions build, pinned upstream commits, patches and the patch set | [runtime-build/README.md](runtime-build/README.md) |

## Contributing

To report a problem with an app, see [REPORTING.md](REPORTING.md). To fix an app, write a patch or open a pull
request, see [CONTRIBUTING.md](CONTRIBUTING.md).

## Licences

ATL WebOS is GPL-3.0 ([LICENSE](LICENSE)). ATL is GPL-3.0; ART and bionic_translation are Apache-2.0 or GPL-3.0 (see
each project). FFmpeg is LGPL-2.1+ in this build (decoders only, no GPL encoders). Each IPK carries its notices in
`licenses/` (generated by `manager/build/mklicenses.py`). `manager/build/jail_app.conf` and `.sig` are LG's files,
downloaded from developer.lge.com and never edited.

ATL WebOS is not affiliated with LG, Google or the ATL project. Android apps you install keep their own licences.
