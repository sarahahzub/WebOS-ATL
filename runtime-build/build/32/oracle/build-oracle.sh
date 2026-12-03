#!/bin/sh
# Oracle host side: start (or reuse) the armel build container and run the
# 32-bit ATL build detached. Usage: sh ~/atl/armhf/build-oracle.sh [all|<stage>...]
# Stages: deps jdk vixl wolfssl bionic art opensles atl (stamps skip finished ones).
# The WebOS-ATL patch series is staged into $W/patches/webosatl/{atl,art} first:
#   ATL_PATCH_DIR (default $WEBOSATL/runtime/patches/android_translation_layer)
#   ART_PATCH_DIR (default $WEBOSATL/runtime/patches/art_standalone), WEBOSATL default ~/webosatl
# e.g. ATL_PATCH_DIR=~/atl2/patches/android_translation_layer for 0001-0044 (adds the unreleased 0043 Starfish
# protocol 2 and 0044 D-pad focus). Remove $W/stamps/<stage>.done to rebuild a stage.
set -eu
W=$HOME/atl/armhf
C=atl32-build
WEBOSATL=${WEBOSATL:-$HOME/webosatl}
ATL_PATCH_DIR=${ATL_PATCH_DIR:-$WEBOSATL/runtime/patches/android_translation_layer}
ART_PATCH_DIR=${ART_PATCH_DIR:-$WEBOSATL/runtime/patches/art_standalone}
mkdir -p "$W/src" "$W/stamps" "$W/logs" "$W/stage" "$W/out" "$W/patches" "$W/test"

if pgrep -f "^bash /w/build-in-container.sh" >/dev/null 2>&1; then
	echo "a build is already running; log: $W/logs/build.log" >&2
	exit 1
fi

for c in atl:$ATL_PATCH_DIR art:$ART_PATCH_DIR; do
	d=$W/patches/webosatl/${c%%:*}
	rm -rf "$d"
	mkdir -p "$d"
	cp "${c#*:}"/*.patch "$d"/
	echo "staged $(ls "$d" | wc -l) patches from ${c#*:} -> $d"
done

if ! sudo docker inspect "$C" >/dev/null 2>&1; then
	sudo docker run -d --name "$C" --platform linux/arm/v5 --cpus 2 \
		-v "$W":/w -v "$W/stage":/tmp/atl32 debian:trixie-slim sleep infinity
elif [ "$(sudo docker inspect -f '{{.State.Running}}' "$C")" != true ]; then
	sudo docker start "$C"
fi

[ $# -gt 0 ] || set -- all
setsid nohup sudo docker exec "$C" setarch linux32 nice -n10 \
	bash /w/build-in-container.sh "$@" >> "$W/logs/build.log" 2>&1 < /dev/null &
echo "started: $*"
echo "log: $W/logs/build.log (per stage: $W/logs/<stage>.log)"
