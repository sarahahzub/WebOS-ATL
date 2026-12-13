#!/bin/sh
# build.sh [OUT]: stubtest.apk - checks of APIs that were StubGen stubs until 0.2.199 (media sessions and controllers,
# Rating, PlaybackParams, AudioTrack stop/params, MediaCodec reset, Display HDR, HorizontalScrollView, drawing order,
# setZ, removeViews). Prints "STUBTEST PASS|FAIL <name>" lines and "STUBTEST DONE pass=N fail=M".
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
cp "$W/base.apk" "$OUT/stubtest.apk"
(cd "$W" && zip -q "$OUT/stubtest.apk" classes.dex)
echo "$OUT/stubtest.apk"
