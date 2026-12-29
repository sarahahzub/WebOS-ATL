#!/bin/sh
# build.sh OUT: OUT/fuzz, the random test of drawing only what changed (fuzz.cpp), with a CPU-only Skia of the pinned commit
# built for this machine (some minutes the first time; SKIA_WORK keeps it).
# Needs Linux with clang, generate-ninja, ninja, git, python3, a JDK's jni.h (JNI_INCLUDE) and the development files of
# freetype, fontconfig, harfbuzz, ICU and zlib.   sh build.sh /tmp && /tmp/fuzz 300 40
set -e
H=$(cd "$(dirname "$0")" && pwd); A=$H/../../build/32/atlskia; W=${SKIA_WORK:-/tmp/atlskia-work}; J=${JNI_INCLUDE:-/usr/lib/jvm/default-java/include}
. "$A/skia.env"
if [ ! -d "$W/skia" ]; then
	git init -q "$W/skia"
	git -C "$W/skia" fetch -q --depth 1 "$SKIA_URL" "$SKIA_REV"
	git -C "$W/skia" checkout -q -f FETCH_HEAD
fi
mkdir -p "$W/skia/out/native"
{ grep -v '^extra_cflags\|^target_cpu\|^#' "$A/args.gn"; echo 'extra_cflags = ["-w"]'; } > "$W/skia/out/native/args.gn"
(cd "$W/skia" && gn gen out/native >/dev/null && ninja -C out/native skia)
clang++ -std=gnu++20 -O2 -fno-exceptions -fno-rtti -w -DSK_R32_SHIFT=16 -I"$W/skia" -I"$J" -I"$J/linux" -o "$1/fuzz" "$H/fuzz.cpp" \
	"$W/skia/out/native/libskia.a" $(pkg-config --libs freetype2 fontconfig) -lz -lpthread -ldl
echo "$1/fuzz"
