# runtime-build: the 32-bit ATL runtime image

Builds `runtime32.sqfs`: Android Translation Layer (ATL), ART, bionic_translation and libopensles-standalone for
armel softfp (armv7), with GTK 4 and the libraries they need, as a relocatable AppDir with a precompiled ART boot
image. `../manager/build/build.sh` turns it into the no-root manager IPK.

The build runs on GitHub Actions (`../.github/workflows/runtime.yml`, started by hand
with `atl-build32.yml`) on one `ubuntu-24.04-arm` runner: its
Neoverse N2 runs AArch32 natively, so there is no emulation.

## Inputs (`atl-build32.yml`)

| input | meaning |
|---|---|
| `patchset` | another branch or tag whose `runtime-build/patchset/` is built; empty = the checked-out branch's |
| `rebuild` | `auto` (default): rebuild only components whose inputs changed, from their cached build directory. `all`: cold build. A comma list (e.g. `art,atl`): rebuild these |
| `name` | build name; the asset is `atl32-<name>-<run_id>.sqfs` (+ `.sha256`) in release `builds-2` |
| `debug` | `true`: add gdbserver and strace to `atl/bin/` and DWARF `.debug` files next to the ATL/ART libraries |

A cold build takes about 40 minutes, a warm one with an ATL change about 25 (most of it the environment image check).

## Components

Build order, names accepted in `patchset/<component>/` and `rebuild`, and pins (`build/32/pins.env`):

| component | also accepted | upstream commit | rebuilt when these change |
|---|---|---|---|
| `vixl` | | ea4fb654 (7.0.0) | its patches |
| `wolfssl` | | ac01707f (v5.9.2-stable) | its patches |
| `bionic` | `bionic_translation` | 6253dec7 | its patches |
| `art` | `art_standalone`, `libcore` | 66a5d907 | its patches, vixl, wolfssl |
| `opensles` | `libopensles-standalone` | bdb857a4 | its patches, art |
| `atl` | `android_translation_layer` | 07c34aba | its patches, bionic, art, opensles |

libcore is part of `art`: a libcore patch goes in `patchset/art/`, with paths relative to the art_standalone root.

## Patches

Applied per component with `git apply`, in this order:

1. `patches/oracle32/NNN-<comp>-*.patch`: build fixes for armel (table below);
2. `patches/oracle32/webosatl/<comp>/`: the ATL WebOS TV series (0001–0044 and later);
3. `patches/oracle32/after/<comp>/`: fixes on top of that series for the 32-bit build;
4. `patchset/<comp>/` in sorted filename order. The [ATL patch guide](patchset/atl/README.md) maps
   patch numbers to subsystems and describes how to compare the resulting source trees.

| patch | component | why |
|---|---|---|
| 001-art-host-arm-armv7-softfp | art_standalone | Debian armel targets armv5te, which lacks ldrex/strex/dmb for ART's atomics: build armv7-a + NEON with the softfp EABI |
| 002-art-addr2line-path | art_standalone | `addr2line` from PATH (pkgforge-dev/android_translation_layer-AppImage) |
| 003-art-dx-heap | art_standalone | dx heap 2048M (the Temurin 8 arm32 JVM is 32-bit) |
| 004-art-wolfssljni-host-cacerts | art_standalone | the host PEM CA bundle when there is no JKS cacerts (pkgforge) |
| 005-art-ipv4-fixes | art_standalone | fall back to AF_INET when IPv6 is missing (pkgforge) |
| 006-vixl-meson-support | vixl | a meson build for vixl 7.0.0 with the A32/T32 targets (pkgforge, from Debian) |
| 007-art-host-arm-gnu23 | art_standalone | C with `-std=gnu23` (liblog uses `bool` without `<stdbool.h>`; trixie's gcc 14 defaults to gnu17) |
| 008-art-liblog-c-if-decl | art_standalone | a C++-style declaration in an `if` that C17/C23 rejects |
| 009-art-arm-glibc-ucontext | art_standalone | `struct ucontext` → `ucontext_t` (glibc ≥ 2.26) |
| 010-art-arm-glibc-mcontext | art_standalone | the arm SIGILL probe's `uc_mcontext` cast under glibc |

`patch-tree.sh <component> [DIR]` makes a checkout of a component with all of these applied in this order (one
commit, branch `series`); new patches are made on top of it (`../CONTRIBUTING.md`).

The patches are the source: the build applies them as they are. A new patch is a `git format-patch` of a commit made
on top of `patch-tree.sh`'s checkout.

## Build steps

- `build/32/Dockerfile`, `env.sh`, `packages.lock`: the build environment (`debian:trixie-slim` armel, packages from
  snapshot.debian.org at 2026-10-12 20:36 UTC, Temurin 8u504 arm32), every package forced to its `packages.lock`
  version. Its GTK is rebuilt by `build/32/gtk/build-gtk.sh` (below).
- `build/32/build-in-container.sh`: the component stages (checkouts of the exact `pins.env` commits).
- `build/32/ci.sh`: the runner side: environment image, cache keys, per-component install capture, then the post
  steps: StubGen (`build/32/stubgen/StubGen.java`), dx, `libatlbmpfix.so` (`build/32/bmpfix/`: apps' JPEG, WebP and
  PNG decoding; the package build replaces it with `bmpfix.sh`'s, whose libraries have NEON), `oracle/bundle32.sh`
  (AppDir, `runtime32/AppRun`) and `oracle/bootimage32.sh` (boot image, squashfs).
- `build/32/oracle/`: the scripts and package list of the original Oracle build (`atl32-build` container) that CI
  reproduces, and `src-fingerprint.txt` (sha256 of every patched source file; the log says `identical to Oracle` or
  shows the diff).

## GTK 4.18.6 with a composite-node backport

The runtime's GTK is Debian trixie's `libgtk-4-1=4.18.6+ds-2`. ATL's SurfaceView hole needs
`gsk_composite_node_new()` with `GSK_PORTER_DUFF_CLEAR` (GTK 4.22), so `build/32/gtk/zz-gsk-composite-node-backport.patch`
backports just that node into the Debian package (cairo drawing and Porter-Duff logic from upstream; on the GPU
renderers CLEAR through an opaque mask is drawn as a real clear; `GSK_COMPOSITE_NODE` comes after the last 4.18 node
type, so the ABI keeps its values). `build-gtk.sh` builds and holds the four debs and checks that
`gsk_composite_node_new` is exported; the build fails if it is not.

## Caches (Actions cache)

| key | content |
|---|---|
| `atl32-env-<snapshot>-<hash of Dockerfile, env.sh, packages.lock, gtk/>` | the build environment image (`docker save`, zstd) |
| `atl32-<comp>-<commit>-inst-<hash>` | the files the component installed into `/tmp/atl32` |
| `atl32-<comp>-<commit>-bld-<env hash>-<run>-<attempt>` | the component's build directory + the source fingerprint it was built from |

An install key covers the environment, the stage script, the commit, the component's patches and the install keys of
its dependencies, so builds of different patch sets never overwrite each other. A restored build directory may come
from another patch set: every source file whose patched content differs gets a new mtime, all others 2000-01-01, so
make/ninja recompile exactly those.

## Known quirks

- The image is not bit-identical between runs (jar timestamps, the boot image records jar checksums).
- Temurin 8 aarch32 sometimes crashes in dx on the N2 runner: `ci.sh` retries dx up to 3 times, and the art stage
  reruns `make -k` up to 3 times.
- `liblog.so` imports `__isoc23_strtoul@GLIBC_2.38` (the environment's glibc 2.41 headers); the image ships glibc
  2.41, so it resolves on the TV.

## libatlskia.so: Skia drawing for the apps that ask for it

`build/32/atlskia/` builds Android's drawing engine (Skia, CPU raster) into one library, `natives/libatlskia.so`. An
app that runs with `ATL_SKIA=1` (the **Drawing: Skia** setting on its card in the manager) draws its views' `Canvas`
through it (`android.atl.SkiaCanvas`, a `GskCanvas`) instead of translating each call into GTK render nodes.

| file | what |
|---|---|
| `atlskia.cpp` | the library: Skia canvas and pixel buffer pool, paint conversion, text with fallback fonts; the GTK bridge (GskPath to SkPath, GdkTexture to SkImage, pixels to one GdkMemoryTexture in the snapshot; GLib/GTK symbols by `dlsym`, no link to GTK); the JNI methods of `SkiaCanvas` |
| `skia.env`, `args.gn` | the Skia commit (branch chrome/m160) and its GN build: no GPU, no PDF, no image codecs, system FreeType and fontconfig |
| `build32.sh` | fetches that commit, builds `libskia.a` with clang (`--target=armv7-linux-gnueabi`, softfp, NEON), links the library (static Skia, hidden symbols); `build/32/skia-stage.sh` runs it in the build container between `ci.sh comp atl` and `ci.sh post` (a workflow step of its own: `ci.sh` and `build-in-container.sh` are hashed into every cache key, so they must stay unchanged), the result is cached by a hash of this folder |
| `test/` | `skiatest.cpp`: 76 pixel checks in the 32-bit build container (`sh test/run.sh`; not on a JVM, the container's JDK is hard-float and the library softfp). `test/app/`: a test APK with 12 drawing cells to compare with and without `ATL_SKIA=1` (`sh test/app/build.sh`) |

Per frame, a flush copies what was drawn into a buffer of a small pool (one spare 1080p screen) and hands it to GTK
as a texture; GTK gives it back when it drops the texture. When GTK draws on the CPU (its cairo renderer, found at the
first flush), the library also raises glibc's mmap and trim thresholds (16 and 10 MB), because that renderer copies
every texture into a new surface and those 8 MB blocks were mmap'd and faulted in every frame; `ATL_SKIA_MALLOC=0`
keeps glibc's defaults, `=1` sets them on any renderer.

Skia must be built with clang: with gcc 14 its raster pipeline gave wrong pixels for blend modes and gradients on
armv7. The Java side is in the patch set (`SkiaCanvas`, `SkiaPaint`, the `WrapperWidget` hook): a view's draw gets a
pixel buffer from a pool, Skia draws into it, and what is drawn goes into GTK's snapshot as one texture whenever GTK has
to draw something itself (background, drawable, text layout, child widgets) and at the end of the view's draw.
