#!/bin/sh
# Builds and runs skiatest.cpp in the 32-bit build container, against the Skia checkout runtime-build/build/32/atlskia/build32.sh made
# (SKIA_WORK, default /tmp/atlskia-work). Usage: sh runtime-build/build/32/atlskia/test/run.sh
set -e
S=$(cd "$(dirname "$0")" && pwd)
W=${SKIA_WORK:-/tmp/atlskia-work}
# the Skia build32.sh made: with the GPU backend (default) or CPU only (ATLSKIA_GPU=0); the checks draw on the CPU either way
if [ "${ATLSKIA_GPU:-1}" = 1 ]; then OUT=armgl DEFS="-DATL_SKIA_GPU -DSK_GANESH -DSK_GL"; else OUT=arm DEFS=; fi
clang++ --target=armv7-linux-gnueabi -std=gnu++20 -O1 -g -march=armv7-a -mfpu=neon -mfloat-abi=softfp -fno-rtti -Wno-writable-strings \
	-DSK_R32_SHIFT=16 -I"$W/skia" -I"${JNI_INCLUDE:-/opt/jdk8/include}" -I"${JNI_INCLUDE:-/opt/jdk8/include}/linux" \
	$DEFS -o /tmp/skiatest "$S/skiatest.cpp" "$W/skia/out/$OUT/libskia.a" $(pkg-config --libs freetype2 fontconfig) -lz -lpthread -ldl
setarch linux32 /tmp/skiatest
