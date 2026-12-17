#!/bin/sh
# Run inside the ARM build environment. The two libraries must come from
# the same patched build. The probe never launches GTK or opens an APK.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
art=${ART_SRC:-/w/src/art_standalone}
lib=${ATL_LIB:-/w/stage/atl/lib}
fw=${ANDROIDFW_LIB:-$lib/art}
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
cc -D_LARGEFILE64_SOURCE -I"${ANDROIDFW_INCLUDE:-$art/libandroidfw/include}" -I"$art/libandroidfw/include" -rdynamic "$here/probe.c" \
    -L"$lib" -L"$fw" -Wl,--allow-shlib-undefined,--no-as-needed \
    -l:libandroid.so.0 -landroidfw -lEGL -lwayland-client -o "$dir/probe"
LD_LIBRARY_PATH="$lib:$fw${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "$dir/probe"
