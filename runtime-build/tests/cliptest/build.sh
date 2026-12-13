#!/bin/sh
# build.sh [OUT]: cliptest.apk, a view that clips without save() first (which Android allows). Before 0.2.189 GskCanvas
# left that push on GTK's state stack and every frame warned "Too many gtk_snapshot_push() calls"; the apk makes the
# warning appear on its own, with shapes drawn before and after each clip so a screenshot shows whether any was lost.
#   sh build.sh && sh nrrun.sh <runtime> cliptest.apk <out> <display> 15
set -e
OUT=${1:-.}
SDK=${ANDROID_SDK:-/opt/android-sdk}
BT=$SDK/build-tools/34.0.0
AJ=$SDK/platforms/android-34/android.jar
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
mkdir -p "$W/res/values" "$W/classes" "$W/gen"
$BT/aapt2 compile --dir "$W/res" -o "$W/res.zip"
$BT/aapt2 link -o "$W/base.apk" -I "$AJ" --manifest "$(dirname "$0")/AndroidManifest.xml" "$W/res.zip" --java "$W/gen"
javac -source 8 -target 8 -nowarn -bootclasspath "$AJ" -cp "$AJ" -d "$W/classes" $(find "$(dirname "$0")/src" "$W/gen" -name '*.java')
$BT/d8 --release --lib "$AJ" --output "$W" $(find "$W/classes" -name '*.class')
cp "$W/base.apk" "$OUT/cliptest.apk"
(cd "$W" && zip -q "$OUT/cliptest.apk" classes.dex) 2>/dev/null || (cd "$W" && zip -q "$(cd "$OUT" && pwd)/cliptest.apk" classes.dex)
echo "$OUT/cliptest.apk"
