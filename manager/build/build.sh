#!/bin/bash
# build.sh RUNTIME32_SQFS VERSION OUT: the no-root ATL WebOS manager (io.github.sarahahzub.webosatl) from source.
#   RUNTIME32_SQFS  a runtime32 CI image (runtime-build/, e.g. atl32-compat22-<run>.sqfs)
#   OUT             output folder: io.github.sarahahzub.webosatl_<VERSION>_arm.ipk
# Sources: this folder (manager/, run, bootimage.sh, dex2oat-nr, AppRun.in, mkipk.py, tools/), ../xdgshim
# (XDGSHIM=<dir> picks another xdgshim source) and ../../native (TV helpers). Needs an aarch64 host with docker, squashfs-tools and the
# Debian trixie armel build container (ATL32_CONTAINER, default atl32-build; image: runtime-build/build/32/Dockerfile).
# One build: the runtime without WebKitGTK, Mesa and GStreamer. Android WebViews run on the TV's own web engine
# (LG's libcbe.so through native/atlcbe, ATL's CbeEngine), so the WebKit stack is not shipped.
set -euo pipefail
IMG=$(readlink -f "$1"); VER=$2; OUT=$(mkdir -p "$3" && readlink -f "$3")
Z=$(cd "$(dirname "$0")" && pwd)
TOP=$(cd "$Z/../.." && pwd)   # the repository: native/, LICENSE, runtime-build/
NAT=$TOP/native
XS=${XDGSHIM:-$Z/../xdgshim}
C=${ATL32_CONTAINER:-atl32-build}
W=$(mktemp -d /tmp/nrbuild.XXXX)
# NR_KEEP_WORK=1 keeps the work dir (staged tree) and prints its path at exit.
if [ -n "${NR_KEEP_WORK:-}" ]; then trap 'rm -f /tmp/atlnr/atl; echo "NR_KEEP_WORK: kept work dir $W"' EXIT; else trap 'sudo rm -rf "$W"; rm -f /tmp/atlnr/atl' EXIT; fi
RT=$W/rt; S=$W/stage/io.github.sarahahzub.webosatl; B=$W/bin-native
echo "== relocatable runtime from $(basename "$IMG")"
sudo unsquashfs -q -d "$RT" "$IMG" >/dev/null; sudo chown -R "$(id -u):$(id -g)" "$RT"
( cd "$RT/atl/sys/lib"
  rm -f libLLVM.so* libgallium-*.so libz3.so* libwebkitgtk-6.0.so* libjavascriptcoregtk-6.0.so* libEGL_mesa.so* libGLX_mesa.so*
  rm -rf dri gbm webkitgtk-6.0
  rm -f ../share/glvnd/egl_vendor.d/50_mesa.json )
rm -f "$RT/atl/lib/java/dex/android_translation_layer/natives/libtranslation_layer_webview.so" "$RT/atl/lib/java/core-all_classes.jar"
# GStreamer's only user outside itself is libwebkitgtk, removed above.
rm -f "$RT/atl/sys/lib"/libgst*.so*
rm -rf "$RT/atl/sys/lib/gstreamer-1.0" "$RT/atl/sys/lib/gstreamer1.0"
# gconv modules are never loaded: libc looks in /usr/lib/arm-linux-gnueabi/gconv, which webOS
# doesn't have, and GCONV_PATH is not set. mime/packages/*.xml are only inputs for
# update-mime-database.
rm -rf "$RT/atl/sys/lib/gconv"
rm -f "$RT/atl/sys/share/mime/packages/"*.xml
# Libraries nothing links to (checked over all DT_NEEDED edges and against
# /proc/*/maps of running apps). Some unlinked ones are kept on purpose because they
# are loaded by name at runtime: librt, libwayland-server, libnss_*, libGLES*.
( cd "$RT/atl/sys/lib"
  rm -f libavfilter.so.10 libplacebo.so.349 liblapack.so.3 libflite_cmu_us_kal16.so.1 libflite_cmu_time_awb.so.1 libflite_cmu_us_rms.so.1
  rm -f libavformat.so.61 libflite_cmu_us_slt.so.1 libflite_cmu_us_awb.so.1 libopenmpt.so.0 libfftw3.so.3 libflite_cmu_us_kal.so.1
  rm -f libgfortran.so.5 libgav1.so.1 libflite_cmu_grapheme_lex.so.1 libsrt-gnutls.so.1.5 liborc-0.4.so.0 libblas.so.3
  rm -f libzmq.so.5 libflite_cmulex.so.1 libmbedcrypto.so.16 libssh.so.4 libnorm.so.1 librubberband.so.2
  rm -f libsodium.so.23 libyuv.so.0 libpgm-5.3.so.0 libbluray.so.2 libavif.so.16 libpocketsphinx.so.3
  rm -f libass.so.9 libsphinxbase.so.3 libgme.so.0 libzimg.so.2 libflite.so.1 librist.so.4
  rm -f libchromaprint.so.1 libabsl_time.so.20240722 libabsl_synchronization.so.20240722 libabsl_time_zone.so.20240722 libabsl_strings.so.20240722 librabbitmq.so.4
  rm -f libserd-0.so.0 liblilv-0.so.0 libdvdread.so.8 libflite_usenglish.so.1 libflite_cmu_indic_lang.so.1 libdvdnav.so.4
  rm -f libvidstab.so.1.1 libzix-0.so.0 libabsl_base.so.20240722 libabsl_strings_internal.so.20240722 libabsl_malloc_internal.so.20240722 libabsl_demangle_internal.so.20240722
  rm -f libabsl_raw_logging_internal.so.20240722 libabsl_debugging_internal.so.20240722 libabsl_throw_delegate.so.20240722 libabsl_symbolize.so.20240722 libabsl_string_view.so.20240722 libabsl_int128.so.20240722
  rm -f libabsl_graphcycles_internal.so.20240722 libabsl_stacktrace.so.20240722 libabsl_spinlock_wait.so.20240722 libabsl_kernel_timeout_internal.so.20240722 libabsl_demangle_rust.so.20240722 libabsl_decode_rust_punycode.so.20240722
  rm -f libpostproc.so.58 libabsl_utf8_for_code_point.so.20240722 libcjson.so.1 libsratom-0.so.0 libsord-0.so.0 libmysofa.so.1
  rm -f libflite_cmu_indic_lex.so.1 libudfread.so.0 libflite_cmu_grapheme_lang.so.1 libbs2b.so.0
)
# drop symlinks whose target was removed
find "$RT/atl/sys/lib" -xtype l -delete
# FFmpeg built from source (runtime-build/build/32/ffmpeg/; same sonames as Debian's, LGPL 2.1+): decoders only, which
# export everything ATL and the ALSA plugins import (only the unused av_vdpau_* calls are gone), and a libavformat with
# only the players' demuxers and protocols, https through the runtime's GnuTLS, which ATL's MediaExtractor, MediaPlayer
# and VideoView load at run time. Debian's build pulls in about 50 encoder and filter libraries; ours links only libc,
# libm, zlib, bzip2, lzma, dav1d and GnuTLS. FFMPEG_LIBS=<dir> takes an earlier `ffmpeg.sh build <dir>` (CI keeps one
# in its cache); without it the libraries are built here, in the build container.
F=${FFMPEG_LIBS:-}
if [ -z "$F" ]; then
  F=$W/ffmpeg
  ATL32_CONTAINER=$C bash "$TOP/runtime-build/build/32/ffmpeg/ffmpeg.sh" build "$F"
fi
for l in libavcodec.so.61 libavutil.so.59 libswscale.so.8 libswresample.so.5 libavformat.so.61; do
  f=$(ls "$F/lib/$l".* 2>/dev/null | head -1)
  [ -n "$f" ] || { echo "FFmpeg build in $F has no $l" >&2; exit 1; }
  cp "$f" "$RT/atl/sys/lib/$l"
done
chmod 644 "$RT/atl/sys/lib/libavcodec.so.61" "$RT/atl/sys/lib/libavutil.so.59" "$RT/atl/sys/lib/libswscale.so.8" "$RT/atl/sys/lib/libswresample.so.5" "$RT/atl/sys/lib/libavformat.so.61"
for l in libavcodec.so.61 libavutil.so.59 libswscale.so.8 libswresample.so.5 libavformat.so.61; do
  arm-linux-gnueabi-readelf -d "$RT/atl/sys/lib/$l" | grep -q "(SONAME).*\\[$l\\]" || { echo "ffmpeg $l SONAME mismatch" >&2; exit 1; }
done
# apps' JPEG, WebP and PNG decoding with NEON (runtime-build/build/32/bmpfix/) in place of the image's
ATL32_CONTAINER=$C bash "$TOP/runtime-build/build/32/bmpfix/bmpfix.sh" build "$W/bmpfix"
cp "$W/bmpfix/libatlbmpfix.so" "$RT/atl/lib/java/dex/android_translation_layer/natives/libatlbmpfix.so"
# GTK's and the manager's SVG pictures (runtime-build/build/32/svgloader/) without librsvg and libxml2
ATL32_CONTAINER=$C bash "$TOP/runtime-build/build/32/svgloader/svgloader.sh" build "$W/svgloader"
cp "$W/svgloader/libpixbufloader_svg.so" "$RT/atl/sys/lib/gdk-pixbuf-2.0/2.10.0/loaders/libpixbufloader_svg.so"
rm -f "$RT/atl/sys/lib/librsvg-2.so.2" "$RT/atl/sys/lib/libxml2.so.2"
# GTK's matrices with the ARMv7 floating point unit (runtime-build/build/32/graphene/) in place of Debian's
ATL32_CONTAINER=$C bash "$TOP/runtime-build/build/32/graphene/graphene.sh" build "$W/graphene"
cp "$W/graphene/libgraphene-1.0.so.0" "$RT/atl/sys/lib/libgraphene-1.0.so.0"
( cd "$RT/atl/sys/lib"
  # libraries only Debian's FFmpeg used
  for l in libOpenCL.so.1 libSvtAv1Enc.so.2 libaom.so.3 libbrotlienc.so.1 libcodec2.so.1.2 libgomp.so.1 libgsm.so.1 libjxl.so.0.11 libjxl_cms.so.0.11 libjxl_threads.so.0.11 liblcms2.so.2 libopenjp2.so.7 librav1e.so.0.7 libshine.so.3 libsnappy.so.1 libsoxr.so.0 libspeex.so.1 libtheoradec.so.1 libtheoraenc.so.1 libtwolame.so.0 libva-drm.so.2 libva-x11.so.2 libva.so.2 libvdpau.so.1 libvpx.so.9 libwebpmux.so.3 libx264.so.164 libx265.so.215 libxvidcore.so.4 libzvbi.so.0; do rm -f "$l" "$l".*; done
  # the GIO libproxy module and the libraries only it needs (GIO falls back to the
  # direct resolver). libresolv.so.2 stays: it is part of glibc.
  rm -f gio/modules/libgiolibproxy.so
  grep -v libgiolibproxy gio/modules/giomodule.cache > "$W/giomodule.cache" && mv "$W/giomodule.cache" gio/modules/giomodule.cache
  for l in libcom_err.so.2 libcurl-gnutls.so.4 libduktape.so.207 libgssapi_krb5.so.2 libk5crypto.so.3 libkeyutils.so.1 libkrb5.so.3 libkrb5support.so.0 liblber.so.2 libldap.so.2 libnghttp2.so.14 libnghttp3.so.9 libngtcp2.so.16 libngtcp2_crypto_gnutls.so.8 libproxy.so.1 libpsl.so.5 libpxbackend-1.0.so librtmp.so.1 libsasl2.so.2 libssh2.so.1; do rm -f "$l" "$l".*; done
  # libsoup was only used by libwebkitgtk, and it links libraries removed above.
  # The a52 ALSA plugin is an AC3 encoder, useless without FFmpeg's encoders.
  rm -f libsoup-3.0.so.0 alsa-lib/libasound_module_pcm_a52.so
)
# Libraries of WebKitGTK and Debian's FFmpeg that nothing loads without them, and JACK: its ALSA plugin has no server
# to talk to on a TV.
( cd "$RT/atl/sys/lib"
  rm -f libmanette-0.2.so.0 libevdev.so.2 libxslt.so.1 libseccomp.so.2 libunibreak.so.6 libxcb-glx.so.0
  rm -f alsa-lib/libasound_module_pcm_jack.so ../share/alsa/alsa.conf.d/50-jack.conf libjack.so.0 libdb-5.3.so
)
# Tools of the Java build
rm -f "$RT/atl/framework/dx.jar" "$RT/atl/lib/java/dx.jar" "$RT/atl/lib/java/core-junit_classes.jar" "$RT/atl/lib/java/junit-runner_classes.jar"
rmdir "$RT/atl/framework"
# The per-type MIME XML files only hold descriptions; lookups use mime.cache and the files
# at the top of share/mime/.
rm -f "$RT/atl/sys/share/mime/"*/*.xml
# X11 compose tables. Keep xkb: GTK crashes at startup without it.
rm -rf "$RT/atl/sys/share/X11/locale"
# What only keyboard settings programs read: drawings of keyboards, and the lists of layouts with their names
rm -rf "$RT/atl/sys/share/X11/xkb/geometry"
rm -f "$RT/atl/sys/share/X11/xkb/rules/"*.xml "$RT/atl/sys/share/X11/xkb/rules/"*.lst
# needed.py treats a dangling symlink as present, which would hide a missing library
find "$RT/atl/sys/lib" -xtype l -delete
M=$(python3 "$Z/needed.py" "$RT/atl" | grep -v -e "^libjavascriptcore" -e "^libwebkitgtk" || true)
[ -z "$M" ] || { echo "missing NEEDED libraries:"; echo "$M"; exit 1; }
python3 "$Z/prepare_runtime.py" "$RT"
sh -n "$RT/AppRun"
python3 "$Z/slim.py" align "$RT/atl/lib/java/dex/android_translation_layer/framework-res.apk"
python3 "$Z/slim.py" store "$RT/atl/lib/java/dex/art/"*-hostdex.jar "$RT/atl/lib/java/dex/android_translation_layer/api-impl.jar"
# ICU data without what no code of the runtime reads (slim.py). The library holds nothing but the data.
ICU=$(cd "$RT/atl/sys/lib" && ls libicudata.so.*)
python3 "$Z/slim.py" icu "$RT/atl/sys/lib/$ICU" "$W/icudt.dat"
docker exec "$C" sh -c 'rm -rf /tmp/nrb-icu; mkdir /tmp/nrb-icu'
docker cp "$W/icudt.dat" "$C":/tmp/nrb-icu/icudt.dat
docker exec -e LIB="$ICU" -e SYM="icudt${ICU##*.}_dat" "$C" sh -ec '
  cd /tmp/nrb-icu
  printf ".section .rodata\n.balign 16\n.globl %s\n.type %s, %%object\n%s:\n.incbin \"icudt.dat\"\n.size %s, .-%s\n.section .note.GNU-stack,\"\",%%progbits\n" "$SYM" "$SYM" "$SYM" "$SYM" "$SYM" > icu.s
  gcc -shared -nostdlib -Wl,-soname,"$LIB" -Wl,-z,max-page-size=4096 -o "$LIB" icu.s
'
docker cp "$C":/tmp/nrb-icu/"$ICU" "$W/$ICU"
docker exec "$C" rm -rf /tmp/nrb-icu
arm-linux-gnueabi-readelf -d "$W/$ICU" | grep -q "(SONAME).*\\[$ICU\\]" || { echo "$ICU: SONAME mismatch" >&2; exit 1; }
arm-linux-gnueabi-readelf -sW "$W/$ICU" > "$W/syms-icu.txt"
grep -q " icudt${ICU##*.}_dat$" "$W/syms-icu.txt" || { echo "$ICU: no data symbol" >&2; exit 1; }
install -m 644 "$W/$ICU" "$RT/atl/sys/lib/$ICU"
# The symbol tables of ART and wolfSSL. Exported names stay for crash reports, and the runtime image (rt/IMAGE) has
# the complete libraries.
( cd "$RT/atl"
  for f in bin/.elf/dex2oat lib/art/libart.so lib/art/libart-compiler.so lib/art/libart-dexlayout.so lib/libvixl.so.* lib/libwolfssl.so.*; do
    [ -L "$f" ] || arm-linux-gnueabi-strip --strip-unneeded "$f"
  done
)
mkdir -p /tmp/atlnr; ln -sfn "$RT/atl" /tmp/atlnr/atl
NR_RT=$RT NR_BI=$W/bi sh "$Z/bootimage.sh"
cp "$W"/bi/boot*.art "$W"/bi/boot*.oat "$W"/bi/boot*.vdex "$RT/atl/lib/java/dex/art/oat/arm/"
cp "$Z/dex2oat-nr" "$RT/atl/bin/dex2oat-nr"; chmod 755 "$RT/atl/bin/dex2oat-nr"
cp "$Z/manager/app-env.conf" "$RT/app-env.conf"; chmod 644 "$RT/app-env.conf"   # per-app switches AppRun applies
echo "== native helpers"
mkdir -p "$B"
sh "$NAT/build.sh" "$B" > "$W/native.log" 2>&1       # atlvdec, atlfix32.so
# the web engine helper atlvdec loads for --atlcbe (WebViews on the TV's own engine, native/atlcbe)
sh "$NAT/atlcbe/build.sh" "$B" > "$W/atlcbe.log" 2>&1 || { tail -20 "$W/atlcbe.log"; exit 1; }
docker exec "$C" rm -rf /tmp/nrb-src /tmp/nrb-out
docker cp "$NAT" "$C":/tmp/nrb-src
docker exec -e SRC=/tmp/nrb-src "$C" sh /tmp/nrb-src/build32.sh /tmp/nrb-out >/dev/null   # atlimg, libatlicon.so, atlglprobe
docker cp "$C":/tmp/nrb-out/atlimg "$B/atlimg"
docker cp "$C":/tmp/nrb-out/libatlicon.so "$B/libatlicon.so"
# the GL driver check AppRun runs before each app (AppRun.in): in the runtime, next to the programs it checks for
docker cp "$C":/tmp/nrb-out/atlglprobe "$RT/atl/bin/atlglprobe"; chmod 755 "$RT/atl/bin/atlglprobe"
# The runtime ships libc.so.6 but not libpthread, librt or libdl, so on webOS 4 (glibc 2.24) the TV's
# copies got loaded and failed against our newer libc (__libc_vfork and other GLIBC_PRIVATE symbols).
# Ship the copies from the build container's glibc, which matches the bundled libc.
for l in libpthread.so.0 librt.so.1 libdl.so.2; do
  docker exec "$C" cat /usr/lib/arm-linux-gnueabi/$l > "$RT/atl/sys/lib/$l"
  chmod 644 "$RT/atl/sys/lib/$l"
done
# Check: no __libc_vfork, and every GLIBC_PRIVATE symbol librt needs exists in our libc.
# objdump writes to files first: with pipefail, grep -q closing the pipe early would fail the step.
for l in libpthread.so.0 librt.so.1 libdl.so.2; do
  arm-linux-gnueabi-objdump -T "$RT/atl/sys/lib/$l" > "$W/syms-$l.txt"
  if grep -q __libc_vfork "$W/syms-$l.txt"; then echo "bundled $l references __libc_vfork" >&2; exit 1; fi
done
arm-linux-gnueabi-objdump -T "$RT/atl/sys/lib/librt.so.1" > "$W/syms-librt.txt"
arm-linux-gnueabi-objdump -T "$RT/atl/sys/lib/libc.so.6" > "$W/syms-libc.txt"
for s in $(grep GLIBC_PRIVATE "$W/syms-librt.txt" | awk '{print $NF}'); do
  grep -q " $s$" "$W/syms-libc.txt" || { echo "bundled libc lacks $s needed by librt" >&2; exit 1; }
done
docker exec "$C" sh -c 'rm -rf /tmp/nrb-x; mkdir /tmp/nrb-x'
docker cp "$XS/." "$C":/tmp/nrb-x/
docker exec "$C" sh -c 'cd /tmp/nrb-x && mkdir -p /tmp/nrb-out && arm-linux-gnueabi-gcc -static -O2 -Wall -Wextra -o /tmp/nrb-out/xdgshim.unstripped *.c -lm && arm-linux-gnueabi-strip -o /tmp/nrb-out/xdgshim /tmp/nrb-out/xdgshim.unstripped'   # xdgshim (strip as a separate step; -s gives different bytes)
docker cp "$C":/tmp/nrb-out/xdgshim "$B/xdgshim"
# Fail if xdgshim doesn't match the tested binary: a source or toolchain change must not ship unnoticed.
XSHA=$(sha256sum "$B/xdgshim" | cut -d' ' -f1)
[ "$XSHA" = "223d2649cf6c98cbea73bfee8511983ba92da955a3fa3f4394d7632deec20695" ] || { echo "xdgshim sha mismatch: $XSHA (expected 223d2649…: buffer descriptors, shown again after Home)"; exit 1; }
# Exercise the same event routing on armel, including keyboard requests before and after focus.
docker cp "$Z/tests/remote.c" "$C":/tmp/nrb-out/remote.c
docker exec "$C" sh -ec '
  cd /tmp/nrb-x
  arm-linux-gnueabi-gcc -O2 -Dmain=shim_main -c main.c -o /tmp/nrb-out/main.o
  arm-linux-gnueabi-gcc -static -O2 -I. -o /tmp/nrb-out/test-remote /tmp/nrb-out/main.o cursor.c group.c pointer.c proxy.c textinput.c video.c wire.c /tmp/nrb-out/remote.c -lm
  /tmp/nrb-out/test-remote
'
docker cp "$Z/manager/nrui.c" "$C":/tmp/nrb-out/nrui.c
docker exec "$C" sh -c 'cd /tmp/nrb-out && gcc -O2 -Wall -o nrui nrui.c $(pkg-config --cflags --libs gtk4)'   # manager window
docker cp "$C":/tmp/nrb-out/nrui "$B/nrui"
# The app's main must be an ELF: the webOS apps repo checker rejects a shell script, and webOS 1 gives
# the luna role only to main. bin/run is a small static ELF that runs sh bin/run.sh (manager/runelf.c).
docker cp "$Z/manager/runelf.c" "$C":/tmp/nrb-out/runelf.c
docker exec "$C" sh -c 'cd /tmp/nrb-out && arm-linux-gnueabi-gcc -static -O2 -Wall -o runelf runelf.c && arm-linux-gnueabi-strip runelf'
docker cp "$C":/tmp/nrb-out/runelf "$B/runelf"
# bundled python3: the TV's may be missing or too old on webOS 4-6
docker cp "$Z/tools/mkpy3.sh" "$C":/tmp/mkpy3.sh
docker exec "$C" sh /tmp/mkpy3.sh >/dev/null
# Pack the stdlib into a .pyc zip (pyz.py). It has to run with the same python3.13 that mkpy3.sh
# packages, so the bytecode magic matches.
docker cp "$Z/pyz.py" "$C":/tmp/pyz.py
docker exec "$C" sh -c 'rm -rf /tmp/pyz-src; mkdir /tmp/pyz-src'
sh "$Z/stage-manager.sh" "$W/pyz-src"   # the scripts whose imports it follows
docker cp "$W/pyz-src/." "$C":/tmp/pyz-src/
docker exec "$C" /usr/bin/python3.13 /tmp/pyz.py /tmp/pyz-src
docker exec "$C" rm -rf /tmp/pyz.py /tmp/pyz-src
docker exec "$C" rm -rf /tmp/py3.tgz; docker exec "$C" tar czf /tmp/py3.tgz -C /tmp py3
docker cp "$C":/tmp/py3.tgz "$W/py3.tgz"; mkdir -p "$W/py3x"; tar xzf "$W/py3.tgz" -C "$W/py3x"
python3 "$Z/prepare_runtime.py" random-wait "$W/py3x/py3/lib"   # as the runtime's, so the package holds one copy
docker exec "$C" rm -rf /tmp/mkpy3.sh /tmp/py3.tgz
docker exec "$C" rm -rf /tmp/nrb-src /tmp/nrb-out /tmp/nrb-x
echo "== stage"
mkdir -p "$S/bin" "$S/run"; chmod 777 "$S/run"
sh "$Z/stage-manager.sh" "$S/bin"
cp "$B/nrui" "$B/xdgshim" "$B/atlfix32.so" "$B/atlimg" "$B/libatlicon.so" "$B/atlvdec" "$B/libatlcbe.so" "$S/bin/"
cp "$Z/manager/run" "$S/bin/run.sh"   # the manager script; bin/run (the ELF above) execs it
# USB jail config (rules 4-5): LG's signed dev-mode jail config for 10.3.x, so the manager's own
# jail (and every wrapper app built from it) mounts the USB sticks webOS mounts itself at /tmp/usb.
# Source: https://developer.lge.com/common/file/DownloadFile.dev?sdkVersion=10.3.2&fileType=conf
# (and &fileType=sig); LG serves the same file for 10.3.0/10.3.1/10.3.2. md5 46922cc48f679ff69b49a34978279570.
# Never edit these files: any change breaks LG's signature and jailer ignores them.
[ "$(md5sum "$Z/jail_app.conf" | cut -d' ' -f1)" = "46922cc48f679ff69b49a34978279570" ] || { echo "jail_app.conf md5 mismatch" >&2; exit 1; }
cp "$Z/jail_app.conf" "$Z/jail_app.conf.sig" "$S/"
chmod 644 "$S/jail_app.conf" "$S/jail_app.conf.sig"
cp "$B/runelf" "$S/bin/run"
cp -a "$W/py3x/py3" "$S/bin/py3"   # bin/py3/bin/python3 with its own loader and libs
cp "$Z/manager/default-icon.png" "$S/bin/default-icon.png"
cp "$Z/manager/art/icon512.png" "$S/bin/logo.png"; cp "$Z/manager/art/icon.png" "$S/icon.png"; cp "$Z/manager/art/splash.png" "$S/splash.png"
chmod 755 "$S"/bin/run "$S"/bin/run.sh "$S"/bin/xdgshim "$S"/bin/nrui "$S"/bin/atlimg "$S"/bin/nrmgr.py "$S"/bin/atlvdec
basename "$IMG" > "$RT/IMAGE"   # the runtime build, named in problem reports
mv "$RT" "$S/rt"; ln -sfn "$S/rt/atl" /tmp/atlnr/atl
# The manager runs jailed as another uid, so every file must be world-readable (a 0660
# bundleapk.py once made nrmgr fail at import). Files 0644 or 0755, dirs 0755, run/ 0777 for logs
# and the PIN. mkipk.py normalizes modes again when packing.
find "$S" -type d -exec chmod 755 {} +
chmod 777 "$S/run"
find "$S" -type f -perm /111 -exec chmod 755 {} +
find "$S" -type f ! -perm /111 -exec chmod 644 {} +
# Only replace identical regular files, with relative links inside this IPK.
same_file() {
  if [ -f "$1" ] && [ ! -L "$1" ] && cmp -s "$1" "$(dirname "$1")/$2"; then
    rm "$1"; ln -s "$2" "$1"
  fi
}
same_file "$S/bin/py3/lib/cacert.pem" ../../../rt/atl/sys/etc/ssl/certs/ca-certificates.crt
# Libraries in bin/py3 that are identical to the runtime's become symlinks into rt/.
# ld-linux is not one of them (same size, different bytes). _test*.so are CPython test modules.
for l in libatomic.so.1 libbz2.so.1.0 libc.so.6 libcrypto.so.3 libexpat.so.1 libgcc_s.so.1 liblzma.so.5 libm.so.6 libssl.so.3 libz.so.1 libzstd.so.1; do
  if cmp -s "$S/bin/py3/lib/$l" "$S/rt/atl/sys/lib/$l"; then
    rm "$S/bin/py3/lib/$l"; ln -s "../../../rt/atl/sys/lib/$l" "$S/bin/py3/lib/$l"
  else
    echo "py3 lib $l differs from the runtime copy (kept, not deduped)" >&2
  fi
done
if [ ! -e "$S/bin/py3/lib/libffi.so.8" ]; then
  ln -s ../../../rt/atl/sys/lib/libffi.so.8 "$S/bin/py3/lib/libffi.so.8"
fi
M=$(python3 "$Z/needed.py" "$S/bin/py3")
[ -z "$M" ] || { echo "bin/py3 misses libraries:"; echo "$M"; exit 1; }
# Last, when every library is in place. Python's files stay as they are: the companion for USB drives checks them.
find "$S/bin/py3" \( -type f -o -type l \) -exec readlink -f {} + | sort -u > "$W/keep"
python3 "$Z/slim.py" gaps "$W/keep" "$S/rt" "$S/bin/py3"
# licence notices, generated from the runtime build's pins, packages.lock and Debian copyright files
python3 "$Z/mklicenses.py" --root "$TOP" --stage "$S/licenses" --variant nonroot --py3 "$S/bin/py3" --runtime-sqfs "$IMG" --container "$C" --nanosvg "$W/svgloader/nanosvg.LICENSE.txt"
# uninstall cleanup (nrmgr.py): the manager's marker service in this package, the helper as bin/clean.ipk
SV=$W/services/io.github.sarahahzub.webosatl.service; mkdir -p "$SV"
cp "$Z/manager/service/service.js" "$SV/service.js"
printf '{"name": "io.github.sarahahzub.webosatl.service", "main": "service.js"}\n' > "$SV/package.json"
printf '{"id": "io.github.sarahahzub.webosatl.service", "description": "ATL WebOS uninstall marker", "services": [{"name": "io.github.sarahahzub.webosatl.service", "description": "ATL WebOS uninstall marker"}]}\n' > "$SV/services.json"
python3 "$Z/mkhelper.py" "$S/bin"
chmod 644 "$S/bin/clean.ipk" "$S/bin/clean.version"
NR_SERVICES=$W/services NR_STAGE=$S NR_OUT=$OUT python3 "$Z/mkipk.py" "$VER"
sha256sum "$B"/* | sed "s#$B/##"
