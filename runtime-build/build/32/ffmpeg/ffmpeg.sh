#!/bin/bash
# ffmpeg.sh: FFmpeg for the runtime, from the release pinned in ffmpeg.env (source checked against its sha256).
#   ffmpeg.sh source DIR        the source tarball into DIR (kept there: an existing, matching file is not fetched again)
#   ffmpeg.sh headers INCDIR    libavformat's public headers into INCDIR/libavformat (ATL's build: MediaExtractor);
#                               plain files of the source, no build needed
#   ffmpeg.sh build OUT         the libraries (build-in-container.sh) in the build container ATL32_CONTAINER (default
#                               atl32-build, a running container of runtime-build/build/32/Dockerfile's image): OUT/lib,
#                               OUT/include, OUT/BUILDINFO. 15-25 minutes; CI caches OUT by a hash of this folder.
# FFMPEG_SRC_DIR: where the tarball is kept (default /tmp/ffmpeg-src).
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd)
. "$H/ffmpeg.env"
SD=${FFMPEG_SRC_DIR:-/tmp/ffmpeg-src}
T=$SD/ffmpeg-$FFMPEG_VERSION.tar.xz

fetch() {
	mkdir -p "$SD"
	if [ ! -f "$T" ] || ! echo "$FFMPEG_SHA256  $T" | sha256sum -c --status; then
		rm -f "$T"
		curl -fsSL --retry 3 -o "$T.part" "$FFMPEG_URL"
		mv "$T.part" "$T"
	fi
	echo "$FFMPEG_SHA256  $T" | sha256sum -c --status || { echo "ffmpeg.sh: $T does not match FFMPEG_SHA256" >&2; exit 1; }
}

case ${1:-} in
source)
	SD=$2; T=$SD/ffmpeg-$FFMPEG_VERSION.tar.xz; fetch; echo "$T" ;;
headers)
	fetch
	mkdir -p "$2/libavformat"
	tar xJf "$T" -C "$2/libavformat" --strip-components=2 \
		"ffmpeg-$FFMPEG_VERSION/libavformat/avformat.h" "ffmpeg-$FFMPEG_VERSION/libavformat/avio.h" \
		"ffmpeg-$FFMPEG_VERSION/libavformat/version.h" "ffmpeg-$FFMPEG_VERSION/libavformat/version_major.h"
	ls "$2/libavformat" ;;
build)
	fetch
	OUT=$(mkdir -p "$2" && cd "$2" && pwd)
	C=${ATL32_CONTAINER:-atl32-build}
	docker exec "$C" rm -rf /tmp/ffmpeg-in /tmp/ffmpeg-out
	docker exec "$C" mkdir -p /tmp/ffmpeg-in
	docker cp "$T" "$C":/tmp/ffmpeg-in/
	docker cp "$H/build-in-container.sh" "$C":/tmp/ffmpeg-in/
	docker cp "$H/ffmpeg.env" "$C":/tmp/ffmpeg-in/
	docker exec -e JOBS "$C" setarch linux32 bash /tmp/ffmpeg-in/build-in-container.sh \
		"/tmp/ffmpeg-in/$(basename "$T")" /tmp/ffmpeg-out
	rm -rf "$OUT" && mkdir -p "$OUT"
	docker cp "$C":/tmp/ffmpeg-out/. "$OUT/"
	docker exec "$C" rm -rf /tmp/ffmpeg-in /tmp/ffmpeg-out
	cat "$OUT/BUILDINFO" ;;
*)
	sed -n '2,10p' "$0"; exit 1 ;;
esac
