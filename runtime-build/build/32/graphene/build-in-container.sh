#!/bin/bash
# build-in-container.sh OUT: libgraphene-1.0.so.0 inside the build container. graphene.sh runs it.
# Debian's armel package targets ARMv5, where every multiplication of a matrix is a call into a software routine; here the
# same source (the installed -dev package's version, with Debian's patches) uses the ARMv7 floating point unit.
# Its NEON code stays off: it changes the types in the public headers, and GTK is compiled against Debian's (scalar).
set -euo pipefail
OUT=$1
W=/tmp/graphene-build
F="-O2 -march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=softfp -fstack-protector-strong -D_FORTIFY_SOURCE=2"
rm -rf "$W" "$OUT" && mkdir -p "$W" "$OUT"

# the image's Debian snapshot, for sources
L=/etc/apt/sources.list.d/graphene.sources
trap 'rm -f "$L"' EXIT
sed 's/^Types: .*/Types: deb-src/' /etc/apt/sources.list.d/debian.sources > "$L"
apt-get update -qq
cd "$W"
apt-get source -qq --only-source "$(dpkg-query -W -f='${source:Package}=${source:Version}' libgraphene-1.0-dev)" >/dev/null

CFLAGS="$F" LDFLAGS="-Wl,-z,relro -Wl,-z,now -Wl,--as-needed" meson setup "$W/b" "$W"/graphene-*/ --prefix=/usr \
	--buildtype=plain --default-library=shared --wrap-mode=nodownload -Dtests=false -Dinstalled_tests=false \
	-Dintrospection=disabled -Darm_neon=false -Dgcc_vector=false > "$W/setup.log" || { tail -20 "$W/setup.log" >&2; exit 1; }
ninja -j"${JOBS:-$(nproc)}" -C "$W/b" > "$W/make.log" || { tail -20 "$W/make.log" >&2; exit 1; }

# the types GTK was compiled with
simd() { grep -E '^# *define GRAPHENE_(HAS|USE)|GRAPHENE_SIMD_S' "$1" | sort; }
D=$(find /usr/lib /usr/include -name graphene-config.h | head -1)
[ -n "$D" ] && [ "$(simd "$D")" = "$(simd "$(find "$W/b" -name graphene-config.h | head -1)")" ] ||
	{ echo "graphene: its types differ from the installed headers" >&2; exit 1; }
cp -L "$W/b/src/libgraphene-1.0.so.0" "$OUT/"
strip --strip-unneeded "$OUT/libgraphene-1.0.so.0"
ls -la "$OUT/libgraphene-1.0.so.0"
