#!/bin/sh
# patch-tree.sh COMPONENT [DIR]: a git checkout of one runtime component with every patch the build applies, in the
# build's order, so a new patch can be made on top of it.
#   COMPONENT  atl | art | bionic | opensles | wolfssl | vixl   (atl = android_translation_layer)
#   DIR        where to put the checkout (default ./<component>-tree)
# The upstream commit is the build's pin (build/32/pins.env). The patches are applied as build/32/build-in-container.sh
# does: patches/oracle32/NNN-<comp>-*.patch, patches/oracle32/webosatl/<comp>/, patches/oracle32/after/<comp>/, then
# patchset/<comp>/, each in sorted order. They are committed as one commit "series" on branch "series": commit your
# change on top and export it with
#   git -C DIR format-patch -1 -o runtime-build/patchset/<comp>/
# then rename the file so it sorts after the existing ones (see CONTRIBUTING.md). Needs git and network access.
set -eu
export LC_ALL=C
R=$(cd "$(dirname "$0")" && pwd)
comp=${1:?usage: patch-tree.sh atl|art|bionic|opensles|wolfssl|vixl [DIR]}
. "$R/build/32/versions.env"
. "$R/build/32/pins.env"
case $comp in
atl | android_translation_layer) comp=atl; url=$ATL_SOURCE/android_translation_layer.git; rev=$ATL_REV ;;
art | art_standalone | libcore) comp=art; url=$ATL_SOURCE/art_standalone.git; rev=$ART_REV ;;
bionic | bionic_translation) comp=bionic; url=$ATL_SOURCE/bionic_translation.git; rev=$BIONIC_REV ;;
opensles | libopensles-standalone) comp=opensles; url=$ATL_SOURCE/libopensles-standalone.git; rev=$OPENSLES_REV ;;
wolfssl) url=$WOLFSSL_URL; rev=$WOLFSSL_REV ;;
vixl) url=$VIXL_URL; rev=$VIXL_REV ;;
*) echo "patch-tree.sh: unknown component $comp" >&2; exit 1 ;;
esac
d=${2:-$PWD/$comp-tree}
[ ! -e "$d" ] || { echo "patch-tree.sh: $d exists" >&2; exit 1; }
# A local clone makes comparison of two series possible without a network
# connection. Always check out the same pinned commit.
if [ -n "${PATCH_SOURCE:-}" ]; then
    git clone -q --local --no-checkout "$PATCH_SOURCE" "$d"
else
    git clone -q --filter=blob:none --no-checkout "$url" "$d"
fi
git -C "$d" checkout -q -B series "$rev"
OP=$R/patches/oracle32
n=0
for p in "$OP"/[0-9][0-9][0-9]-"$comp"-*.patch "$OP"/webosatl/"$comp"/*.patch "$OP"/after/"$comp"/*.patch \
	"$R"/patchset/"$comp"/*.patch; do
	[ -f "$p" ] || continue
	git -C "$d" apply --whitespace=nowarn "$p" || { echo "patch-tree.sh: $(basename "$p") does not apply" >&2; exit 1; }
	n=$((n + 1))
done
git -C "$d" add -A
git -C "$d" -c user.name=patch-tree -c user.email=patch-tree@localhost commit -q --allow-empty \
	-m "series: $n patches on $comp $(echo "$rev" | cut -c1-8)"
echo "$d: $comp at $(echo "$rev" | cut -c1-8) with $n patches applied (branch series)"
echo "Source tree: $(git -C "$d" rev-parse HEAD^{tree})"
