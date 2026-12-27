#!/bin/sh
# build.sh [OUT]: audiotest.apk, players that open, play and release sound at the same time (see MainActivity.java)
set -e
OUT=${1:-.}
SDK=${ANDROID_SDK:-/opt/android-sdk}
BT=$SDK/build-tools/${BUILD_TOOLS:-36.0.0}
AJ=$SDK/platforms/android-34/android.jar
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
mkdir -p "$W/res/values" "$W/classes" "$W/gen"
$BT/aapt2 compile --dir "$W/res" -o "$W/res.zip"
$BT/aapt2 link -o "$W/base.apk" -I "$AJ" --manifest "$(dirname "$0")/AndroidManifest.xml" "$W/res.zip" --java "$W/gen"
javac -source 8 -target 8 -nowarn -bootclasspath "$AJ:$BT/core-lambda-stubs.jar" -cp "$AJ" -d "$W/classes" $(find "$(dirname "$0")/src" "$W/gen" -name '*.java')
$BT/d8 --release --min-api 21 --lib "$AJ" --output "$W" $(find "$W/classes" -name '*.class')
cp "$W/base.apk" "$OUT/audiotest.apk"
(cd "$W" && zip -q "$OUT/audiotest.apk" classes.dex) 2>/dev/null || (cd "$W" && zip -q "$(cd "$OUT" && pwd)/audiotest.apk" classes.dex)
echo "$OUT/audiotest.apk"
