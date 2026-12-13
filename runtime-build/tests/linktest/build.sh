#!/bin/sh
# build.sh [OUT]: linktest.apk, a page hands an atltest:// link back to the app as a sign-in page does (see
# MainActivity.java; on the harness linkrun.sh runs it with fakecbe.py standing in for the TV's web engine)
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
javac -source 8 -target 8 -nowarn -bootclasspath "$AJ" -cp "$AJ" -d "$W/classes" $(find "$(dirname "$0")/src" "$W/gen" -name '*.java')
$BT/d8 --release --lib "$AJ" --output "$W" $(find "$W/classes" -name '*.class')
cp "$W/base.apk" "$OUT/linktest.apk"
(cd "$W" && zip -q "$OUT/linktest.apk" classes.dex) 2>/dev/null || (cd "$W" && zip -q "$(cd "$OUT" && pwd)/linktest.apk" classes.dex)
echo "$OUT/linktest.apk"
