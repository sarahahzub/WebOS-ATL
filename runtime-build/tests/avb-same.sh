#!/bin/sh
# A change to just one copy can pass bench tests and leave the TV unchanged.
set -eu
R=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
git -C "$T" init -q
LC_ALL=C
export LC_ALL
for p in "$R"/patchset/atl/*.patch; do
	grep -Eq '^\+\+\+ b/src/api-impl-jni/(audio/(atl_avb\.[ch]|ac3\.h)|wl_queue_fix\.c)$' "$p" || continue
	git -C "$T" apply --whitespace=nowarn --include='src/api-impl-jni/audio/atl_avb.*' \
		--include='src/api-impl-jni/audio/ac3.h' --include='src/api-impl-jni/wl_queue_fix.c' "$p"
done
for p in "$R"/patchset/atl/*.patch; do
	grep -q '^+++ b/src/api-impl-jni/drm/atl_drm_provider\.h$' "$p" || continue
	git -C "$T" apply --whitespace=nowarn --include='src/api-impl-jni/drm/atl_drm_provider.h' "$p"
done

compare_source() {
	cmp "$R/../native/$1" "$T/src/api-impl-jni/$2" || {
		echo "::error::$1 differs from the runtime version in $2"
		exit 1
	}
	echo "Verified $1"
}
for f in atl_avb.c atl_avb.h ac3.h; do
	compare_source "atlvdec/$f" "audio/$f"
done
compare_source atlglprobe/wl_queue_fix.c wl_queue_fix.c
compare_source drm/atl_drm_provider.h drm/atl_drm_provider.h
