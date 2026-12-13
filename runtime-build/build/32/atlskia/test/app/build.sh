#!/bin/sh
# build.sh [out.apk]: the visual test app of libatlskia.so (a custom View with 12 cells: gradient, blend, color matrix,
# layers, clipPath + sweep, strokes/arcs/points, bitmap shaders, drawColor(mode), text). Needs the Android SDK
# (ANDROID_SDK, default /opt/android-sdk: build-tools 36.0.0 and platform android-35) and a JDK.
# Run it with and without ATL_SKIA=1 in a runtime and compare the screenshots: without Skia the multiply blend, the
# color matrix, the layer alpha, the sweep gradient, the points and drawColor(mode) cells are wrong.
set -e
H=$(cd "$(dirname "$0")" && pwd)
SDK=${ANDROID_SDK:-/opt/android-sdk}; BT=$SDK/build-tools/36.0.0; AJ=$SDK/platforms/android-35/android.jar
OUT=${1:-$H/skiatest.apk}
W=$(mktemp -d)
mkdir -p "$W/cls" "$W/dex"
"$BT/aapt2" link -o "$W/base.apk" --manifest "$H/AndroidManifest.xml" -I "$AJ" --min-sdk-version 28 --target-sdk-version 34
javac -nowarn --release 8 -Xlint:-options -encoding UTF-8 -cp "$AJ" -d "$W/cls" "$H"/src/com/atl/skiatest/*.java
"$BT/d8" --min-api 28 --lib "$AJ" --output "$W/dex" $(find "$W/cls" -name '*.class')
cp "$W/base.apk" "$W/unsigned.apk" && (cd "$W/dex" && zip -q -j ../unsigned.apk classes.dex)
keytool -genkeypair -keystore "$W/debug.keystore" -storepass android -keypass android -alias k -dname "CN=test" \
	-keyalg RSA -keysize 2048 -validity 10000 >/dev/null 2>&1
"$BT/zipalign" -f 4 "$W/unsigned.apk" "$W/aligned.apk"
"$BT/apksigner" sign --ks "$W/debug.keystore" --ks-pass pass:android --key-pass pass:android --out "$OUT" "$W/aligned.apk"
rm -rf "$W"
echo "$OUT"
