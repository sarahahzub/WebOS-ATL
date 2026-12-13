#!/bin/sh
# clearkey-test.sh: the runtime's ClearKey (android/media/AtlAes.java, AtlClearKey.java) on a plain JVM, against
# FIPS-197, NIST SP 800-38A and the JDK's own AES/CTR, plus the key requests and license responses ExoPlayer and apps
# use (clearkey/ClearKeyTest.java). The files are rebuilt from the patch set, as the build makes them (the patch set
# creates them, so its patches that touch them apply to an empty tree). Run by the build (atl-build.yml).
set -eu
R=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
git -C "$T" init -q
F='src/api-impl/android/media/Atl{Aes,ClearKey}.java'
for p in "$R"/patchset/atl/*.patch; do
	grep -q '^+++ b/src/api-impl/android/media/Atl\(Aes\|ClearKey\)\.java$' "$p" || continue
	git -C "$T" apply --whitespace=nowarn --include='src/api-impl/android/media/AtlAes.java' \
		--include='src/api-impl/android/media/AtlClearKey.java' "$p" ||
		{ echo "::error::clearkey-test: $(basename "$p") does not apply to the ClearKey files"; exit 1; }
done
M=$T/src/api-impl/android/media
[ -f "$M/AtlAes.java" ] && [ -f "$M/AtlClearKey.java" ] ||
	{ echo "::error::clearkey-test: no patch in runtime-build/patchset/atl/ makes $F"; exit 1; }
mkdir "$T/out"
javac -nowarn -d "$T/out" "$M/AtlAes.java" "$M/AtlClearKey.java" "$R/tests/clearkey/ClearKeyTest.java" ||
	{ echo "::error::clearkey-test: the ClearKey files do not compile"; exit 1; }
java -cp "$T/out" android.media.ClearKeyTest 2>"$T/log" || { cat "$T/log"; echo "::error::clearkey-test: failed"; exit 1; }
