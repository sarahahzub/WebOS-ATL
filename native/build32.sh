#!/bin/sh
# build32.sh [out-dir]: the payload helpers built in the 32-bit build container (Debian trixie armel, the
# environment the runtime32 image is built in; on Oracle the running container "atl32-build"):
#   atlimg   icon renderer against the runtime's gdk-pixbuf, glib and libwebp (dynamic, runs on the image's loader)
#   libatlicon.so  pixel loops of the manager's icon and splash (C library only; the VFP every TV's processor has)
#   atlglprobe  GL driver check AppRun runs before each app (links libEGL.so.1/libGLESv2.so.2; runs on the image's
#            loader with the TV's driver, see atlglprobe/atlglprobe.c)
# atlvdec and atlfix32.so come from build.sh (debian:stretch-slim); xdgshim from ../manager/xdgshim.
# Usage on the host: docker exec -i atl32-build sh < native/build32.sh   (with this tree copied to /tmp/src),
# or inside any Debian trixie armel system with gcc, libgdk-pixbuf-2.0-dev, libwebp-dev: sh native/build32.sh
set -e
S=${SRC:-$(cd "$(dirname "$0")" 2>/dev/null && pwd || echo /tmp/src/native)}
O=$(mkdir -p "${1:-$S/out}" && cd "${1:-$S/out}" && pwd)
[ "$(dpkg --print-architecture 2>/dev/null)" = armel ] || { echo "build32.sh: run in a Debian trixie armel system" >&2; exit 1; }
W=$(mktemp -d)
# same file names as in the release build (the source file name is recorded in the binary)
cp "$S/atlimg/atlimg.c" "$S/atlicon/atlicon.c" "$S/atlglprobe/atlglprobe.c" "$S/atlglprobe/wl_queue_fix.c" "$W/"
cd "$W"
gcc -O2 -Wall -o "$O/atlimg" atlimg.c $(pkg-config --cflags --libs gdk-pixbuf-2.0 libwebp)
gcc -O2 -Wall -Wextra -ffp-contract=off -march=armv7-a -mfpu=vfpv3-d16 -mfloat-abi=softfp -fPIC -fvisibility=hidden \
	-shared -s -Wl,-z,defs,-z,max-page-size=4096 -o "$O/libatlicon.so" atlicon.c
# wl_queue_fix.c: wl_event_queue_destroy for GPU drivers that destroy a queue with proxies still attached (exported,
# so the TV's driver calls it instead of libwayland-client's)
gcc -O2 -Wall -s -Wl,--export-dynamic-symbol=wl_event_queue_destroy -o "$O/atlglprobe" atlglprobe.c wl_queue_fix.c \
	-lEGL -lGLESv2 -lwayland-client -ldl
cd / && rm -rf "$W"
sha256sum "$O/atlimg" "$O/libatlicon.so" "$O/atlglprobe"
