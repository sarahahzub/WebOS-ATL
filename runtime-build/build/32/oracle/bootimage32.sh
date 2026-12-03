#!/bin/bash
# bootimage32.sh [AppDir] [out.sqfs]: run INSIDE the atl32-build container after bundle32.sh. Ships a prebuilt ART
# boot image (speed filter, like runtime/build/bootimage.sh does for the 64-bit image) and writes the squashfs.
# ART finds the boot image at <dir of libart.so>/../java/dex/art/oat/<isa>/boot.art, but it checks the jar
# locations recorded in it against the realpath() of that dir. On the TV libart.so is loaded as
# /tmp/atl32/atl/lib/art/libart.so (AppRun's symlink), which resolves to the mount point of runtime32.sqfs
# (init.sh: ATL_MOUNT, default /media/developer/webosatl/runtime32). So the image is generated from a copy of the
# AppDir at exactly that path. Without it every app's first start compiles a verify-only boot image into its HOME.
set -euo pipefail
A=${1:-/w/AppDir32}
OUT=${2:-/w/out/runtime32.sqfs}
M=${ATL_MOUNT:-/media/developer/webosatl/runtime32}
R=/tmp/atl32/atl
H=/tmp/atl32-bootimage-home
O=$A/atl/lib/java/dex/art/oat/arm
cmp -s "$R/lib/java/dex/art/core-oj-hostdex.jar" "$A/atl/lib/java/dex/art/core-oj-hostdex.jar" ||
	{ echo "bootimage32: $A is not a bundle of $R (core-oj differs)" >&2; exit 1; }
rm -rf "$O" "$M" "$H"
mkdir -p "$(dirname "$M")" "$H"
cp -a "$A" "$M"
# libart.so from $M (its realpath is the TV path); any class: ART creates the runtime (and so the boot image)
# before it looks the class up. ART runs `dex2oat` from PATH: a wrapper that starts $M's dex2oat with $M's
# libraries the same way (an rpath'd ELF would load the build prefix's libart and record other jar paths)
LP=$M/atl/lib:$M/atl/lib/art:$M/atl/lib/java/dex/art/natives
mkdir -p "$H/bin"
printf '#!/bin/sh\nexec /lib/ld-linux.so.3 --library-path "%s" "%s" "$@"\n' "$LP" "$M/atl/bin/.elf/dex2oat" > "$H/bin/dex2oat"
chmod 755 "$H/bin/dex2oat"
PATH=$H/bin:$PATH HOME=$H /lib/ld-linux.so.3 --library-path "$LP" "$M/atl/bin/.elf/dalvikvm" \
	-cp "$M/atl/lib/java/dex/android_translation_layer/api-impl.jar" NoSuchClass > "$H.log" 2>&1 || true
grep -a -E "dex2oat took|ClassNotFoundException: NoSuchClass|Could not create image" "$H.log" | cut -c1-200 | head -4
mkdir -p "$O"
for f in "$H"/.cache/art/arm/*@art@oat@boot*; do
	[ -f "$f" ] && cp "$f" "$O/${f##*@}"
done
n=$(ls "$O" | grep -c '\.oat$' || true)
[ "$n" -ge 3 ] || { echo "bootimage32: only $n boot .oat files" >&2; exit 1; }
echo "bootimage32: $n boot oat files, $(du -sh "$O" | cut -f1) in $O, for jars in $M (cache name: $(ls "$H"/.cache/art/arm | head -1 | sed 's/@boot.*//'))"
rm -rf "$H" "$M"
mkdir -p "$(dirname "$OUT")"
mksquashfs "$A" "$OUT" -comp gzip -noappend -all-root -quiet
sha256sum "$OUT" | tee "$OUT.sha256"
ls -la "$OUT"
