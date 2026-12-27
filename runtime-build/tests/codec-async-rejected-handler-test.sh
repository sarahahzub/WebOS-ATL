#!/bin/sh
set -eu
R=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
git -C "$T" init -q
git -C "$T" apply --include='src/api-impl/android/media/MediaCodecAsync.java' "$R/patchset/atl/0900-codec-and-extractor.patch"
git -C "$T" apply "$R/patchset/atl/1580-codec-async-rejected-handler.patch"
mkdir "$T/out"
javac -nowarn -d "$T/out" "$T"/src/api-impl/android/media/MediaCodecAsync.java "$R"/tests/codec-async-rejected-handler/android/os/*.java "$R"/tests/codec-async-rejected-handler/android/media/*.java
java -cp "$T/out" android.media.AsyncRejectTest
