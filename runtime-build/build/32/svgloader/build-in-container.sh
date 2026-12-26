#!/bin/bash
# build-in-container.sh OUT: libpixbufloader_svg.so inside the build container. svgloader.sh runs it.
set -euo pipefail
OUT=$1
H=$(cd "$(dirname "$0")" && pwd)
. "$H/nanosvg.env"
W=/tmp/svgloader-build
rm -rf "$W" "$OUT" && mkdir -p "$W" "$OUT"
curl -fsSL --retry 3 -o "$W/nanosvg.tar.gz" "$NANOSVG_URL"
echo "$NANOSVG_SHA256  $W/nanosvg.tar.gz" | sha256sum -c --status || { echo "svgloader: nanosvg does not match NANOSVG_SHA256" >&2; exit 1; }
tar xzf "$W/nanosvg.tar.gz" -C "$W" --strip-components=1
# the shapes in a mask or a clip path are not part of the picture, also when these stand in <defs>
N=$W/src/nanosvg.h
D='strcmp(el, "defs") == 0 || strcmp(el, "mask") == 0 || strcmp(el, "clipPath") == 0'
sed -i -e "s/} else if (strcmp(el, \"defs\") == 0) {/} else if ($D) {/" -e "s/^\tif (p->defsFlag) {\$/&\n\t\tif ($D) p->defsFlag++;/" \
	-e 's/p->defsFlag = 0;/p->defsFlag--;/' "$N"
[ "$(grep -c 'strcmp(el, "clipPath") == 0' "$N") $(grep -c 'p->defsFlag\(++\|--\| = 1\);' "$N")" = "3 3" ] ||
	{ echo "svgloader: nanosvg.h has other code than expected" >&2; exit 1; }
gcc -O2 -march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=softfp -fPIC -shared -fvisibility=hidden -fstack-protector-strong \
	-D_FORTIFY_SOURCE=2 -Wall -Wextra -Wno-unused-parameter -isystem "$W/src" -o "$OUT/libpixbufloader_svg.so" "$H/svgloader.c" \
	$(pkg-config --cflags --libs gdk-pixbuf-2.0 gio-2.0 cairo) -lm \
	-Wl,--as-needed -Wl,-z,noexecstack -Wl,-z,relro -Wl,-z,now
strip --strip-unneeded "$OUT/libpixbufloader_svg.so"
cp "$W/LICENSE.txt" "$OUT/nanosvg.LICENSE.txt"
ls -la "$OUT/libpixbufloader_svg.so"
rm -rf "$W"
