#!/bin/sh
# avb-same.sh: Mode B's app side (atl_avb.c, atl_avb.h) is one file in two places: native/atlvdec/, which the bench
# (native/atlvdec/avbtest.py) builds avbclient from, and the runtime, where the patch set makes
# src/api-impl-jni/audio/. They must be the same file: 0.2.205 changed only the bench's copy, the bench passed and the
# TV kept the old code. Rebuilds the runtime's copy from the patch set (the patch set creates the file, so its patches
# that touch it apply to an empty tree) and compares. Run by the build before anything else (atl-build.yml).
set -eu
R=$(cd "$(dirname "$0")/.." && pwd)
N=$R/../native/atlvdec
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
git -C "$T" init -q
for p in "$R"/patchset/atl/*.patch; do
	grep -q '^+++ b/src/api-impl-jni/audio/atl_avb\.[ch]$' "$p" || continue
	git -C "$T" apply --whitespace=nowarn --include='src/api-impl-jni/audio/atl_avb.*' "$p" ||
		{ echo "::error::avb-same: $(basename "$p") does not apply to the runtime's atl_avb files"; exit 1; }
done
rc=0
for f in atl_avb.c atl_avb.h; do
	if cmp -s "$T/src/api-impl-jni/audio/$f" "$N/$f"; then
		echo "avb-same: $f: the runtime's is the bench's"
	else
		echo "::error::avb-same: $f differs between native/atlvdec/ and the runtime (runtime-build/patchset/atl/): add a patch with the change (runtime-build/patch-tree.sh)"
		diff -u "$T/src/api-impl-jni/audio/$f" "$N/$f" | head -60 || true
		rc=1
	fi
done
exit $rc
