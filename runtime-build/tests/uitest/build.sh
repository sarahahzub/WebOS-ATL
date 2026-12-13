#!/bin/sh
# build.sh [OUT]: uitest.apk - screen test cases
set -e
OUT=$(cd "${1:-.}" && pwd)
SDK=${ANDROID_SDK:-/opt/android-sdk}
BT=$SDK/build-tools/34.0.0
AJ=$SDK/platforms/android-34/android.jar
H=$(cd "$(dirname "$0")" && pwd)
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
mkdir -p "$W/classes" "$W/gen"
$BT/aapt2 compile --dir "$H/res" -o "$W/res.zip"
$BT/aapt2 link -o "$W/base.apk" -I "$AJ" --manifest "$H/AndroidManifest.xml" --java "$W/gen" "$W/res.zip"
# named classes only: d8 8.2.2 mis-handles some anonymous ones
javac -source 8 -target 8 -nowarn -bootclasspath "$AJ" -cp "$AJ" -d "$W/classes" $(find "$H/src" "$W/gen" -name '*.java')
$BT/d8 --release --lib "$AJ" --output "$W" $(find "$W/classes" -name '*.class')
cp "$W/base.apk" "$OUT/uitest.apk"
(cd "$W" && zip -q "$OUT/uitest.apk" classes.dex)
echo "$OUT/uitest.apk"
