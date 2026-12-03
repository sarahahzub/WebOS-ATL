#!/bin/bash
# bundle32.sh [out-dir]: run INSIDE the atl32-build container (debian trixie armel, `setarch linux32`) after the
# atl stage and post32.sh. Packs the 32-bit ATL (prefix /tmp/atl32/atl) and every Debian armel library it needs
# into an AppDir (default /w/AppDir32) that runs on a glibc 2.35 armhf/softfp userland (the LG TV, /lib/ld-linux.so.3):
#   AppRun                 sh launcher (works with the TV's busybox sh): links /tmp/atl32/atl -> <AppDir>/atl,
#                          sets the environment and starts android-translation-layer through the bundled loader
#   atl/                   the ATL prefix tree (bin lib share framework): ATL, ART, dex2oat, api-impl.jar ...
#   atl/bin/<x>            sh wrappers; the real ELF programs are atl/bin/.elf/<x> (so ART's exec of dex2oat and
#                          WebKit's helper processes also use the bundled loader and libraries)
#   atl/sys/lib            ld-linux.so.3 + Debian's libc, GTK4, WebKitGTK, mesa (llvmpipe/softpipe), ffmpeg, ...
#   atl/sys/lib/<module dirs>  gio, gdk-pixbuf loaders, dri, gbm, alsa-lib, gstreamer-1.0, gconv, webkitgtk-6.0
#   atl/sys/share          glib schemas, alsa config, glvnd vendor file, fontconfig, X11 locale, mime, certs
# Every absolute path (pixbuf loader cache, gio cache, fontconfig, compiled-in ATL/ART paths) is under
# /tmp/atl32/atl, which AppRun makes a symlink to the mounted image, so the image works wherever it is mounted.
# The boot image is generated afterwards (bootimage32.sh) because it needs a running runtime.
set -euo pipefail
P=/tmp/atl32/atl
OUT=${1:-/w/AppDir32}
L=/usr/lib/arm-linux-gnueabi
S=$OUT/atl/sys
log() { echo "[bundle32 $(date -u +%T)] $*"; }

rm -rf "$OUT"
mkdir -p "$OUT/atl" "$S/lib" "$S/share"
log "copy prefix tree $P"
cp -a "$P/bin" "$P/lib" "$P/share" "$OUT/atl/"
[ -d "$P/framework" ] && cp -a "$P/framework" "$OUT/atl/"
[ -d "$P/etc" ] && cp -a "$P/etc" "$OUT/atl/"
# build-only files
rm -rf "$OUT/atl/lib/pkgconfig" "$OUT/atl/lib/cmake" "$OUT/atl/share/man" "$OUT/atl/share/doc" "$OUT/atl/bin/wolfssl-config"
find "$OUT/atl/lib" -name '*.a' -delete -o -name '*.la' -delete

# dlopen()ed module directories (copied whole; their dependencies are resolved below)
mods="gio/modules gdk-pixbuf-2.0 dri gbm alsa-lib webkitgtk-6.0 gconv"
for m in $mods; do
	[ -e "$L/$m" ] || { log "no $L/$m"; continue; }
	mkdir -p "$S/lib/$(dirname "$m")"
	cp -a "$L/$m" "$S/lib/$m"
done
rm -f "$S/lib/gio/modules/giomodule.cache" "$S/lib/gio/modules/libdconfsettings.so"
# GStreamer (WebKit media): the base set only
mkdir -p "$S/lib/gstreamer-1.0"
for g in coreelements app playback typefindfunctions audioconvert audioresample videoconvertscale autodetect \
		pulseaudio volume isomp4 matroska audioparsers videoparsersbad opus vorbis vpx libav gio; do
	if [ -f "$L/gstreamer-1.0/libgst$g.so" ]; then cp -a "$L/gstreamer-1.0/libgst$g.so" "$S/lib/gstreamer-1.0/"; fi
done
[ -d "$L/gstreamer1.0/gstreamer-1.0" ] && mkdir -p "$S/lib/gstreamer1.0" && cp -a "$L/gstreamer1.0/gstreamer-1.0" "$S/lib/gstreamer1.0/"
# mesa: libgallium + the EGL vendor (dispatch through libglvnd); the GL libs come in as dependencies
cp -a "$L"/libgallium-*.so "$L"/libEGL_mesa.so.0* "$S/lib/"
for f in "$L"/libGLESv1_CM.so.1* "$L"/libGLESv2.so.2* "$L"/libEGL.so.1* "$L"/libGLX_mesa.so.0* "$L"/libgbm.so.1*; do
	if [ -e "$f" ]; then cp -a "$f" "$S/lib/"; fi
done
mkdir -p "$S/share/glvnd/egl_vendor.d"
sed 's#"library_path" *: *"[^"]*"#"library_path" : "libEGL_mesa.so.0"#' /usr/share/glvnd/egl_vendor.d/50_mesa.json \
	> "$S/share/glvnd/egl_vendor.d/50_mesa.json"

# ELF closure: every ELF in the image -> ldd -> copy what is not in the image yet into sys/lib
log "resolve shared library dependencies"
declare -A have
while IFS= read -r f; do have[$(basename "$f")]=1; done < <(find "$OUT/atl" \( -type f -o -type l \) -name '*.so*')
pass=0
while :; do
	pass=$((pass + 1))
	added=0
	while IFS= read -r f; do
		if ! file -b "$f" | grep -q '^ELF 32-bit'; then continue; fi
		while read -r name path; do
			[ -n "$path" ] && [ -f "$path" ] || continue
			[ -n "${have[$name]:-}" ] && continue
			cp -L "$path" "$S/lib/$name"
			have[$name]=1
			added=$((added + 1))
		done < <(LD_LIBRARY_PATH="$P/lib:$P/lib/art:$S/lib" ldd "$f" 2>/dev/null | awk '$2 == "=>" && $3 ~ /^\// { print $1, $3 }')
	done < <(find "$OUT/atl" -type f \( -name '*.so*' -o -perm -u+x \) ! -name '*.jar' ! -name '*.apk')
	log "pass $pass: +$added libraries"
	[ "$added" = 0 ] && break
done
# the loader, plus libc pieces that are dlopen()ed rather than linked
cp -L /lib/ld-linux.so.3 "$S/lib/ld-linux.so.3"
for f in libnss_files.so.2 libnss_dns.so.2 libresolv.so.2 libthread_db.so.1; do
	if [ -e "$L/$f" ]; then cp -L "$L/$f" "$S/lib/$f"; fi
done
# glibc stubs (libdl/libpthread/librt are merged into libc since 2.34, but the
# sonames are still needed): the ldd closure above only sees the image's own
# ELFs; these sonames are pulled in by host-side libraries outside the image
# at runtime (exact loader unidentified — ATL_GL is absent from the app env,
# so it is not the LG GL path). Without bundled copies the loader falls back
# to the host (possibly ancient) libs — on webOS 6.0 the system libdl lacks
# _dl_catch_error (GLIBC_PRIVATE) and the translation layer dies at the
# loader (2026-11-24; canary run 45464423714 proves the fix by outcome).
for f in libdl.so.2 libpthread.so.0 librt.so.1; do
	if [ -e "$L/$f" ]; then cp -L "$L/$f" "$S/lib/$f"; fi
done

# data files
log "data files"
mkdir -p "$S/share/glib-2.0"
cp -a /usr/share/glib-2.0/schemas "$S/share/glib-2.0/"
glib-compile-schemas "$S/share/glib-2.0/schemas"
cp -a /usr/share/alsa "$S/share/"
[ -d /usr/share/X11/locale ] && mkdir -p "$S/share/X11" && cp -a /usr/share/X11/locale "$S/share/X11/"
[ -d /usr/share/X11/xkb ] && mkdir -p "$S/share/X11" && cp -a /usr/share/X11/xkb "$S/share/X11/"
[ -d /usr/share/mime ] && cp -a /usr/share/mime "$S/share/"
mkdir -p "$S/share/fonts" "$S/etc/fonts" "$S/etc/ssl/certs"
cp -a /usr/share/fonts/truetype/dejavu "$S/share/fonts/"
cp /etc/ssl/certs/ca-certificates.crt "$S/etc/ssl/certs/"
cat > "$S/etc/fonts/fonts.conf" <<'EOF'
<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "urn:fontconfig:fonts.dtd">
<fontconfig>
  <dir>/tmp/atl32/atl/sys/share/fonts</dir>
  <dir>/usr/share/fonts</dir>
  <cachedir prefix="xdg">fontconfig32</cachedir>
  <cachedir>/tmp/atl32-fontconfig</cachedir>
  <alias><family>sans-serif</family><prefer><family>DejaVu Sans</family></prefer></alias>
  <alias><family>serif</family><prefer><family>DejaVu Serif</family></prefer></alias>
  <alias><family>monospace</family><prefer><family>DejaVu Sans Mono</family></prefer></alias>
</fontconfig>
EOF

# module caches with /tmp/atl32/atl paths: generated through the bundled tree at that path
log "module caches"
mkdir -p /tmp/atl32-bundle && rm -f /tmp/atl32-bundle/atl && ln -s "$OUT/atl" /tmp/atl32-bundle/atl
B=/tmp/atl32-bundle/atl/sys
GPB=$(ls -d "$S"/lib/gdk-pixbuf-2.0/2.10.0)
LD_LIBRARY_PATH=$S/lib GDK_PIXBUF_MODULEDIR=${GPB/$S/$B}/loaders "$L/gdk-pixbuf-2.0/gdk-pixbuf-query-loaders" \
	| sed "s#$B#/tmp/atl32/atl/sys#g" > "$GPB/loaders.cache"
LD_LIBRARY_PATH=$S/lib "$L/glib-2.0/gio-querymodules" "$S/lib/gio/modules"
rm -f /tmp/atl32-bundle/atl

# ART/ATL are built with debug info (330 MB): keep the symbol tables (atlfix backtraces), drop the DWARF
log "strip debug info"
find "$OUT/atl/bin" "$OUT/atl/lib" -type f | while IFS= read -r f; do
	if file -b "$f" | grep -q '^ELF 32-bit.*with debug_info'; then strip --strip-debug "$f"; fi
done

# programs: bin/<x> becomes a wrapper that runs bin/.elf/<x> through the bundled loader
log "program wrappers"
mkdir -p "$OUT/atl/bin/.elf"
wrap() { # <dir> <name>
	local d=$1 n=$2 rel
	rel=${d#$OUT/atl/}
	mkdir -p "$d/.elf"
	mv "$d/$n" "$d/.elf/$n"
	cat > "$d/$n" <<EOF
#!/bin/sh
# runtime32: start .elf/$n with the image's loader and libraries (see AppRun)
R=/tmp/atl32/atl
exec "\$R/sys/lib/ld-linux.so.3" --library-path "\${ATL32_LIBRARY_PATH:-\$R/lib:\$R/lib/art:\$R/lib/java/dex/art/natives:\$R/sys/lib:\$R/sys/lib/pulseaudio}" --argv0 "\$0" "\$R/$rel/.elf/$n" "\$@"
EOF
	chmod 755 "$d/$n"
}
for f in "$OUT"/atl/bin/*; do
	if [ -f "$f" ] && file -b "$f" | grep -q '^ELF 32-bit'; then wrap "$OUT/atl/bin" "$(basename "$f")"; fi
done
for f in "$S"/lib/webkitgtk-6.0/WebKit*Process "$S"/lib/webkitgtk-6.0/MiniBrowser; do
	if [ -f "$f" ]; then wrap "$S/lib/webkitgtk-6.0" "$(basename "$f")"; fi
done
if [ -f "$S/lib/gstreamer1.0/gstreamer-1.0/gst-plugin-scanner" ]; then
	wrap "$S/lib/gstreamer1.0/gstreamer-1.0" gst-plugin-scanner
fi
# dx is a bash script (needs a JVM; not used at runtime)
rm -f "$OUT/atl/bin/dx"

cp /w/runtime32/AppRun "$OUT/AppRun"
chmod 755 "$OUT/AppRun"
{
	echo "runtime32 $(date -u +%FT%TZ)"
	cat /w/out/VERSION
	echo "glibc $(ldd --version | head -1 | awk '{print $NF}') (bundled loader /lib/ld-linux.so.3 of Debian trixie armel)"
	echo "gtk4 $(pkg-config --modversion gtk4)"
} > "$OUT/VERSION"

# video-hole feature flag (plan 3.1): the rebuilt GTK exports
# gsk_composite_node_new; check the BUNDLED lib (ground truth about what
# ships), not the build container's copy. No FEATURES file = magenta path.
# GTK-BUNDLE-GATE (last line of defence): if the backport patch is in the
# tree but the bundled lib lacks ANY of the six composite-node symbols,
# FAIL the build - a stock lib must never ship green again (run 7 /
# envcheck 46137564234). If the patch is genuinely absent, the magenta path
# is legitimate: log and continue as before. The patch is mounted ro at
# /w/build/gtk/ by ci.sh dock() ($H:/w/build:ro).
# NOTE: never grep -q nm -D output under pipefail (SIGPIPE trap, runs 4-7):
# nm's output is captured once, then grepped from the variable.
VH_PATCH=/w/build/gtk/zz-gsk-composite-node-backport.patch
VH_SYMBOLS="gsk_composite_node_new gsk_composite_node_get_type gsk_composite_node_get_child gsk_composite_node_get_mask gsk_composite_node_get_operator gsk_porter_duff_get_type"
vh_missing=""
if command -v nm >/dev/null 2>&1 && [ -f "$S/lib/libgtk-4.so.1" ]; then
	nmout=$(nm -D "$S/lib/libgtk-4.so.1" 2>/dev/null) || nmout=""
	for vsym in $VH_SYMBOLS; do
		echo "$nmout" | grep -E " $vsym(@@[^[:space:]]+)?$" >/dev/null || vh_missing="$vh_missing $vsym"
	done
else
	vh_missing=" $VH_SYMBOLS"
fi
if [ -z "$vh_missing" ]; then
	echo "video-hole=clear" > "$OUT/atl/FEATURES"
	log "FEATURES: video-hole=clear (all six composite-node symbols in bundled libgtk-4)"
elif [ -f "$VH_PATCH" ]; then
	echo "GTK-BUNDLE-GATE: FAIL: backport patch present ($VH_PATCH) but bundled libgtk-4.so.1 lacks:${vh_missing}" >&2
	echo "GTK-BUNDLE-GATE: bundled lib sha256 $(sha256sum "$S/lib/libgtk-4.so.1" 2>/dev/null | cut -c1-64)" >&2
	echo "GTK-BUNDLE-GATE: refusing to ship stock GTK as green (see run 7 / envcheck 46137564234)" >&2
	exit 1
else
	log "FEATURES: no video-hole (stock libgtk-4, magenta path; no backport patch in tree)"
fi

log "done: $(du -sh "$OUT" | cut -f1) in $OUT, $(ls "$S/lib" | wc -l) entries in atl/sys/lib"
