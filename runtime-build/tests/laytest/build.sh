#!/bin/sh
# build.sh [OUT]: laytest.apk, the player control bar of react-native-video and what that library does to it:
# the play/pause slot measured at the whole player size once playback starts (reLayout), then the whole bar measured
# again when OK shows it (reLayoutControls), under a parent whose requestLayout() does nothing (React Native).
# On Android the second measure gives the slot its button size back; the log says what each step left.
#   sh build.sh && sh nrrun.sh <runtime> laytest.apk <out> <display> 15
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
cp "$W/base.apk" "$OUT/laytest.apk"
(cd "$W" && zip -q "$OUT/laytest.apk" classes.dex) 2>/dev/null || (cd "$W" && zip -q "$(cd "$OUT" && pwd)/laytest.apk" classes.dex)
echo "$OUT/laytest.apk"
