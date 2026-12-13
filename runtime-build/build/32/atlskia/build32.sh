#!/bin/sh
# build32.sh [out-dir]: libatlskia.so, Android's drawing engine (Skia: CPU raster, and GPU on GLES) for ATL's on-screen views, built for
# armv7 softfp in the 32-bit build container (Debian trixie armel + clang; same environment as native/build32.sh).
#   - Skia is built from the pinned commit with only what ATL needs (raster + Ganesh GLES; no PDF, XPS, image codecs) and linked
#     statically with hidden symbols, so it cannot clash with anything in the AppImage;
#   - GTK/GLib functions are resolved at run time (dlsym), see atlskia.cpp.
# Needs: clang, generate-ninja (gn), ninja, git, python3, libfreetype-dev libfontconfig-dev (clang and gn are not in the CI image:
# build/32/skia-stage.sh runs apt-get update and installs them)
# zlib1g-dev (all of them already in atl32-build; clang and generate-ninja are installed here).
# Usage in the container: sh runtime-build/build/32/atlskia/build32.sh [out-dir]    (SKIA_WORK=/dir keeps the Skia checkout between runs)
# Skia's GPU backend (Ganesh on GLES, no EGL/X11 helper: atlskia.cpp hands it the TV's GL functions) and atlskia.cpp's GPU
# drawing are in by default (used with ATL_SKIA_GPU=1 at run time, the manager's "Skia GPU"); 2.2 MB. ATLSKIA_GPU=0:
# CPU raster only, 1.25 MB.
set -e
S=$(cd "$(dirname "$0")" && pwd)
O=$(mkdir -p "${1:-$S/out}" && cd "${1:-$S/out}" && pwd)
W=${SKIA_WORK:-/tmp/atlskia-work}
. "$S/skia.env"
[ "$(dpkg --print-architecture 2>/dev/null)" = armel ] || { echo "build32.sh: run in a Debian trixie armel system" >&2; exit 1; }
if ! command -v clang >/dev/null || ! command -v gn >/dev/null; then
	apt-get install -y --no-install-recommends clang generate-ninja >/dev/null
fi
mkdir -p "$W"
if [ ! -d "$W/skia/.git" ]; then
	git init -q "$W/skia"
	git -C "$W/skia" remote add origin "$SKIA_URL"
fi
git -C "$W/skia" fetch -q --depth 1 origin "$SKIA_REV"
git -C "$W/skia" checkout -q -f FETCH_HEAD
# no third-party source is needed: FreeType and fontconfig are the system's (the runtime's), images are not decoded here
OUT=arm DEFS=
if [ "${ATLSKIA_GPU:-1}" = 1 ]; then
	OUT=armgl DEFS="-DATL_SKIA_GPU -DSK_GANESH -DSK_GL"
	mkdir -p "$W/skia/out/$OUT"
	sed -e 's/^skia_use_gl = false/skia_use_gl = true\nskia_use_egl = false\nskia_use_x11 = false\nskia_gl_standard = "gles"/' \
	    -e 's/^skia_enable_ganesh = false/skia_enable_ganesh = true/' "$S/args.gn" > "$W/skia/out/$OUT/args.gn"
else
	mkdir -p "$W/skia/out/$OUT"
	cp "$S/args.gn" "$W/skia/out/$OUT/args.gn"
fi
(cd "$W/skia" && setarch linux32 gn gen out/$OUT >/dev/null && setarch linux32 ninja -C out/$OUT skia)
# libatlskia.so: our code + Skia, nothing exported but JNI_OnLoad
clang++ --target=armv7-linux-gnueabi -std=gnu++20 -O2 -fPIC -fvisibility=hidden -fno-exceptions -fno-rtti \
	-march=armv7-a -mfpu=neon -mfloat-abi=softfp -Wall -Wno-unused-function -Wno-writable-strings \
	-DSK_R32_SHIFT=16 $DEFS -I"$W/skia" -I"${JNI_INCLUDE:-/opt/jdk8/include}" -I"${JNI_INCLUDE:-/opt/jdk8/include}/linux" \
	-shared -Wl,-soname,libatlskia.so -o "$O/libatlskia.so" "$S/atlskia.cpp" \
 -Wl,--exclude-libs,ALL -Wl,--gc-sections -Wl,-z,defs \
	"$W/skia/out/$OUT/libskia.a" $(pkg-config --libs freetype2 fontconfig) -lz -lpthread -ldl
strip --strip-unneeded "$O/libatlskia.so"
ls -la "$O/libatlskia.so"
sha256sum "$O/libatlskia.so"
