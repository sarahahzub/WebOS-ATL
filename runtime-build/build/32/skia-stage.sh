#!/bin/bash
# skia-stage.sh: libatlskia.so (Android's drawing engine, Skia on the CPU or the GPU, for apps that run with ATL_SKIA=1) into
# ATL's natives dir of the stage (<D>/stage/atl/lib/java/dex/android_translation_layer/natives/), between `ci.sh comp atl`
# and `ci.sh post` (post32 then bundles the stage). Built in the same 32-bit build container as the other stages, with clang,
# from the pinned Skia (atlskia/skia.env): 10-15 minutes, so the result is kept in <D>/cache/libatlskia.so, which the workflow
# restores from and saves to an Actions cache keyed by a hash of atlskia/.
#
# This is a separate script, not a stage of ci.sh / build-in-container.sh, on purpose: those two files are part of the cache
# keys (ci.sh.envhash(), build-in-container.sh.scripth), so any edit to them invalidates the build environment image and
# every component cache (hours of rebuilding). Do not move this into them.
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd)
D=${D:-${RUNNER_TEMP:-/tmp}/a32}
C=$D/cache
IMG=atl32-env
mkdir -p "$D"/{tmp,cache,stage}

if [ "${1:-}" = "--in-container" ]; then
	P=/tmp/atl32/atl DEX=/tmp/atl32/atl/lib/java/dex/android_translation_layer
	mkdir -p "$DEX/natives"
	if [ -f /w/cache/libatlskia.so ]; then
		echo "libatlskia.so from the cache"
	else
		# the image has no apt lists (env.sh removes them) and neither clang nor gn: install them from the image's Debian snapshot
		apt-get update -qq
		apt-get install -y -qq --no-install-recommends clang generate-ninja >/dev/null
		rm -rf /w/tmp/atlskia && mkdir -p /w/tmp/atlskia
		SKIA_WORK=/w/tmp/skia-work sh /w/build/atlskia/build32.sh /w/tmp/atlskia
		cp /w/tmp/atlskia/libatlskia.so /w/cache/libatlskia.so
	fi
	install -m 755 /w/cache/libatlskia.so "$DEX/natives/libatlskia.so"
	file "$DEX/natives/libatlskia.so"
	exit 0
fi

[ -d "$D/stage/atl" ] || { echo "no atl stage in $D/stage: run ci.sh comp atl first"; exit 1; }
docker run --rm --platform linux/arm/v5 -e JOBS \
	-v "$H":/w/build:ro -v "$C":/w/cache -v "$D/tmp":/w/tmp -v "$D/stage":/tmp/atl32 \
	"$IMG" setarch linux32 bash /w/build/skia-stage.sh --in-container
