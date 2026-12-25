#!/bin/bash
# bmpfix.sh build OUT: OUT/libatlbmpfix.so, built in the build container ATL32_CONTAINER (default atl32-build, a running
# container of runtime-build/build/32/Dockerfile's image). About a minute.
# The package build puts it in place of the runtime image's: build/32/build-in-container.sh links that one with Debian's
# libraries, and a change to that file rebuilds every component.
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd)
[ "${1:-}" = build ] && [ -n "${2:-}" ] || { sed -n '2,3p' "$0"; exit 1; }
OUT=$(mkdir -p "$2" && cd "$2" && pwd)
C=${ATL32_CONTAINER:-atl32-build}
docker exec "$C" rm -rf /tmp/bmpfix-in /tmp/bmpfix-out
docker cp "$H" "$C":/tmp/bmpfix-in
docker exec -e JOBS "$C" setarch linux32 bash /tmp/bmpfix-in/build-in-container.sh /tmp/bmpfix-out
docker cp "$C":/tmp/bmpfix-out/libatlbmpfix.so "$OUT/"
docker exec "$C" rm -rf /tmp/bmpfix-in /tmp/bmpfix-out
