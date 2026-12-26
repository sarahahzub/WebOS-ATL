#!/bin/bash
# svgloader.sh build OUT: OUT/libpixbufloader_svg.so (GTK's and the manager's SVG pictures) and OUT/nanosvg.LICENSE.txt,
# built in the build container ATL32_CONTAINER (default atl32-build, a running container of
# runtime-build/build/32/Dockerfile's image). A few seconds.
# The package build puts it in place of the runtime image's, which loads librsvg and libxml2 (6.8 MB).
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd)
[ "${1:-}" = build ] && [ -n "${2:-}" ] || { sed -n '2,4p' "$0"; exit 1; }
OUT=$(mkdir -p "$2" && cd "$2" && pwd)
C=${ATL32_CONTAINER:-atl32-build}
docker exec "$C" rm -rf /tmp/svgloader-in /tmp/svgloader-out
docker cp "$H" "$C":/tmp/svgloader-in
docker exec "$C" setarch linux32 bash /tmp/svgloader-in/build-in-container.sh /tmp/svgloader-out
docker cp "$C":/tmp/svgloader-out/. "$OUT/"
docker exec "$C" rm -rf /tmp/svgloader-in /tmp/svgloader-out
