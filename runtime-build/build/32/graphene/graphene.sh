#!/bin/bash
# graphene.sh build OUT: OUT/libgraphene-1.0.so.0 (GTK's matrices, points and rectangles), built in the build container
# ATL32_CONTAINER (default atl32-build, a running container of runtime-build/build/32/Dockerfile's image). About 20 seconds.
# The package build puts it in place of the runtime image's, which is Debian's.
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd)
[ "${1:-}" = build ] && [ -n "${2:-}" ] || { sed -n '2,3p' "$0"; exit 1; }
OUT=$(mkdir -p "$2" && cd "$2" && pwd)
C=${ATL32_CONTAINER:-atl32-build}
docker exec "$C" rm -rf /tmp/graphene-in /tmp/graphene-out
docker cp "$H" "$C":/tmp/graphene-in
docker exec -e JOBS "$C" setarch linux32 bash /tmp/graphene-in/build-in-container.sh /tmp/graphene-out
docker cp "$C":/tmp/graphene-out/libgraphene-1.0.so.0 "$OUT/"
docker exec "$C" rm -rf /tmp/graphene-in /tmp/graphene-out
