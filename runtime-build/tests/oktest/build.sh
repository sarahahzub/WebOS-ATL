#!/bin/sh
# build.sh [OUT]: oktest.apk - a held OK on a focused ImageButton (a GtkButton in ATL) must click it once, as on
# Android. Prints "OKTEST click N" per click and "OKTEST DONE clicks=N" 12 s after the start; hold OK (KP_Enter or
# Return) for 3 s between 4 and 7 s.
set -e
OUT=$(cd "${1:-.}" && pwd)
SDK=${ANDROID_SDK:-/opt/android-sdk}
BT=$SDK/build-tools/34.0.0
AJ=$SDK/platforms/android-34/android.jar
H=$(cd "$(dirname "$0")" && pwd)
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
mkdir -p "$W/classes" "$W/gen"
$BT/aapt2 link -o "$W/base.apk" -I "$AJ" --manifest "$H/AndroidManifest.xml" --java "$W/gen"
# named classes only: d8 8.2.2 mis-handles some anonymous ones
javac -source 8 -target 8 -nowarn -bootclasspath "$AJ" -cp "$AJ" -d "$W/classes" $(find "$H/src" -name '*.java')
$BT/d8 --release --lib "$AJ" --output "$W" $(find "$W/classes" -name '*.class')
cp "$W/base.apk" "$OUT/oktest.apk"
(cd "$W" && zip -q "$OUT/oktest.apk" classes.dex)
echo "$OUT/oktest.apk"
