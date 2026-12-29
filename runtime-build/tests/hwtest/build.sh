#!/bin/sh
# build.sh [OUT]: hwtest.apk, asks for the hardware an app can see (see MainActivity.java)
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
cp "$W/base.apk" "$OUT/hwtest.apk"
(cd "$W" && zip -q "$OUT/hwtest.apk" classes.dex) 2>/dev/null || (cd "$W" && zip -q "$(cd "$OUT" && pwd)/hwtest.apk" classes.dex)
echo "$OUT/hwtest.apk"
