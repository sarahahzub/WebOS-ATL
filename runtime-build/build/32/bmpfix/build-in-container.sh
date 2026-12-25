#!/bin/bash
# build-in-container.sh OUT: libatlbmpfix.so (apps' JPEG, WebP and PNG decoding) with its own static libjpeg-turbo,
# libwebp, libpng and zlib-ng, inside the build container. bmpfix.sh runs it.
# Debian's armel packages target ARMv5: libwebp, libpng and zlib have no NEON code, and libjpeg-turbo looks for "neon"
# in /proc/cpuinfo, where a 64-bit kernel writes "asimd". The runtime needs ARMv7 with NEON anyway (ART, Skia), so the
# same sources are built for it. The versions are the installed -dev packages' (packages.lock), with Debian's patches.
set -euo pipefail
OUT=$1
H=$(cd "$(dirname "$0")" && pwd)
. "$H/imagelibs.env"
J=${JOBS:-$(nproc)}
W=/tmp/bmpfix-build
F="-O2 -march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=softfp -fPIC -fstack-protector-strong -D_FORTIFY_SOURCE=2"
rm -rf "$W" "$OUT" && mkdir -p "$W/src" "$OUT"

# the image's Debian snapshot, for sources
L=/etc/apt/sources.list.d/bmpfix.sources
trap 'rm -f "$L"' EXIT
sed 's/^Types: .*/Types: deb-src/' /etc/apt/sources.list.d/debian.sources > "$L"
apt-get update -qq
cd "$W/src"
for p in libjpeg62-turbo-dev libwebp-dev libpng-dev; do
	apt-get source -qq --only-source "$(dpkg-query -W -f='${source:Package}=${source:Version}' "$p")" >/dev/null
done
curl -fsSL --retry 3 -o zlib-ng.tar.gz "$ZLIBNG_URL"
echo "$ZLIBNG_SHA256  zlib-ng.tar.gz" | sha256sum -c --status || { echo "bmpfix: zlib-ng does not match ZLIBNG_SHA256" >&2; exit 1; }
tar xzf zlib-ng.tar.gz

build() { # name source-dir target options...
	local n=$1 s=$2 t=$3; shift 3
	{ cmake -S "$s" -B "$W/$n" -G Ninja -DCMAKE_BUILD_TYPE=None -DCMAKE_SYSTEM_PROCESSOR=armv7l -DBUILD_SHARED_LIBS=OFF \
		-DCMAKE_C_FLAGS="$F" -DCMAKE_ASM_FLAGS="$F" "$@" && ninja -j"$J" -C "$W/$n" $t; } > "$W/$n.log" 2>&1 ||
		{ tail -30 "$W/$n.log"; exit 1; }
}
build jpeg libjpeg-turbo-*/ jpeg-static -DENABLE_SHARED=OFF -DWITH_SIMD=ON -DREQUIRE_SIMD=ON -DWITH_TURBOJPEG=OFF -DWITH_JPEG8=OFF
build webp libwebp-*/ "webp sharpyuv" -DWEBP_BUILD_CWEBP=OFF -DWEBP_BUILD_DWEBP=OFF -DWEBP_BUILD_GIF2WEBP=OFF \
	-DWEBP_BUILD_IMG2WEBP=OFF -DWEBP_BUILD_VWEBP=OFF -DWEBP_BUILD_WEBPINFO=OFF -DWEBP_BUILD_WEBPMUX=OFF \
	-DWEBP_BUILD_EXTRAS=OFF -DWEBP_BUILD_ANIM_UTILS=OFF
build zlib "zlib-ng-$ZLIBNG_VERSION" "" -DZLIB_COMPAT=ON -DZLIB_ENABLE_TESTS=OFF -DZLIBNG_ENABLE_TESTS=OFF -DWITH_GTEST=OFF
mkdir "$W/png"
{ cd "$W/png" && CFLAGS="$F" "$W"/src/libpng1.6-*/configure --enable-arm-neon=yes --disable-shared --enable-static &&
	make -j"$J" libpng16.la; } > "$W/png.log" 2>&1 || { tail -30 "$W/png.log"; exit 1; }

I=${JNI_INCLUDE:-/opt/jdk8/include}
gcc $F -Wall -Wextra -Wno-unused-parameter -shared -fvisibility=hidden -I"$I" -I"$I/linux" -I"$W/jpeg" \
	-o "$OUT/libatlbmpfix.so" "$H/atlbmpfix.c" "$W/jpeg/libjpeg.a" "$W/webp/libwebp.a" "$W/webp/libsharpyuv.a" \
	"$W/png/.libs/libpng16.a" "$(find "$W/zlib" -name 'libz*.a' | head -1)" -lm -ldl -lpthread \
	-Wl,--exclude-libs,ALL -Wl,-z,noexecstack -Wl,-z,relro
strip --strip-unneeded "$OUT/libatlbmpfix.so"
ls -la "$OUT/libatlbmpfix.so"
rm -rf "$W"
