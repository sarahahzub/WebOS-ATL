#!/bin/sh
# post32.sh: run on the Oracle host after the atl stage of the 32-bit build (the 32-bit runtime32 counterpart of
# runtime/build/post-atl.sh). The Java side is arch-independent, so it uses the same inputs as the 64-bit build:
#  1. StubGen (host JDK >= 17): fill api-impl with every public SDK API ATL lacks, re-dex with the build's dx,
#     install into stage/atl.
#  2. libatlbmpfix.so for armv7 softfp (runtime/bmpfix/atlbmpfix.c, static libjpeg/libpng/libwebp/zlib) into
#     ATL's natives dir, built in the atl32-build container.
# Inputs: ~/atl2/sdk/{android.jar,asm.jar,asm-tree.jar}, ~/atl2/stubgen/StubGen.class, $WEBOSATL/runtime/bmpfix
set -eu
W=$HOME/atl/armhf
S=$HOME/atl2
WEBOSATL=${WEBOSATL:-$HOME/webosatl}
C=atl32-build
P=$W/stage/atl
DEX=$P/lib/java/dex/android_translation_layer
HAX=$W/src/android_translation_layer/build/src/api-impl/hax.jar
[ -f "$HAX" ] || { echo "no $HAX (run the atl stage first)"; exit 1; }
mkdir -p "$W/logs" "$W/tmp"

cd "$S/stubgen"
java -Xmx3g -cp "$S/sdk/asm.jar:$S/sdk/asm-tree.jar:." StubGen "$S/sdk/android.jar" "$HAX" \
	"$P/lib/java/core-all_classes.jar" "$W/tmp/hax-full.jar" "$W/logs/stubgen-report.txt"
rm -f "$W/tmp/api-impl-full.jar"
# dx of the 32-bit build (armel Temurin 8 in the container), the same tool the atl stage used
sudo docker exec "$C" setarch linux32 nice -n10 sh -c \
	"PATH=/tmp/atl32/atl/bin:/opt/jdk8/bin:\$PATH JAVA_TOOL_OPTIONS=-Xmx1536m dx --dex --output=/w/tmp/api-impl-full.jar /w/tmp/hax-full.jar"
sudo install -m 644 "$W/tmp/api-impl-full.jar" "$DEX/api-impl.jar"
ls -la "$DEX/api-impl.jar"

rm -rf "$W/tmp/bmpfix" && mkdir -p "$W/tmp/bmpfix"
cp "$WEBOSATL/runtime/bmpfix/atlbmpfix.c" "$W/tmp/bmpfix/"
sudo docker exec -w /w/tmp/bmpfix "$C" setarch linux32 nice -n10 sh -c '
	set -e
	L=/usr/lib/arm-linux-gnueabi
	gcc -O2 -march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=softfp -Wall -Wextra -Wno-unused-parameter -shared -fPIC \
		-fvisibility=hidden -I/w/src/art_standalone/libnativehelper/include/nativehelper -o libatlbmpfix.so atlbmpfix.c \
		$L/libjpeg.a $L/libwebp.a $L/libsharpyuv.a $L/libpng16.a $L/libz.a -lm -ldl -lpthread -Wl,--exclude-libs,ALL \
		-Wl,-z,noexecstack
	strip --strip-unneeded libatlbmpfix.so'
sudo mkdir -p "$DEX/natives"
sudo install -m 755 "$W/tmp/bmpfix/libatlbmpfix.so" "$DEX/natives/libatlbmpfix.so"
file "$DEX/natives/libatlbmpfix.so"
ls -la "$DEX" "$DEX/natives"
echo "post32: done"
