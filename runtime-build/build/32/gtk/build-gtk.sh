#!/bin/bash
# build-gtk.sh: rebuild Debian's GTK 4.18.6+ds-2 with the GskCompositeNode
# backport (zz-gsk-composite-node-backport.patch, same directory) and
# install + hold the resulting debs.
#
# Runs in two places:
#   - CI: the atl32-env image build (Dockerfile: setarch linux32 bash
#     /env/gtk/build-gtk.sh). The env image is the ONLY place a system
#     package survives across CI stages: every component (vixl..atl,
#     post/bundle) runs in a FRESH container from the env image, so a
#     build-in-container.sh stage that did dpkg -i would lose the new
#     GTK before the atl stage ever saw it. Baking it into the env image
#     is the correct form of the plan's "new stage in build-in-container.sh".
#   - Oracle dev path: the opt-in `gtk` stage of
#     oracle/build-in-container.sh, with this directory staged at /w/gtk/.
#
# Caching (plan: "do not rebuild it every run"): the built debs are kept
# in GTK_DEB_DIR (default: <script dir>/debs) next to a .patch-sha256
# file. A later run with an unchanged patch installs the cached debs
# instead of rebuilding (the full GTK build on armel takes tens of
# minutes). ci.sh envhash() covers this patch + this script, so the env
# image (and hence the rebuild) only changes when one of them changes.
#
# Env vars:
#   SNAPSHOT    Debian snapshot, same as env.sh (default 20261012T203600Z)
#   GTK_DEB_DIR where the built debs + SHA256SUMS live (default <dir>/debs)
#   GTK_JOBS    parallel jobs for dpkg-buildpackage (default nproc)
set -euo pipefail

DIR=$(cd "$(dirname "$0")" && pwd)
PATCH=$DIR/zz-gsk-composite-node-backport.patch
SNAPSHOT=${SNAPSHOT:-20261012T203600Z}
DEB_DIR=${GTK_DEB_DIR:-$DIR/debs}
JOBS=${GTK_JOBS:-$(nproc)}
DEBS="libgtk-4-1 libgtk-4-dev libgtk-4-common gir1.2-gtk-4.0"

log() { echo "[gtk $(date -u +%T)] $*"; }
[ -f "$PATCH" ] || { echo "no $PATCH" >&2; exit 1; }
PATCH_SHA=$(sha256sum < "$PATCH" | cut -c1-64)
mkdir -p "$DEB_DIR"

gtk_lib() { # path of the installed libgtk-4.so.1
	dpkg -L libgtk-4-1 2>/dev/null | grep '/libgtk-4.so.1$' | head -1
}

# VH-DIAG: the six public symbols the composite-node backport adds
# (five gsk_composite_node_* + gsk_porter_duff_get_type, per
# debian/libgtk-4-1.symbols.in). Run 4 (45967840780) paradox: dh_makeshlibs
# PASSED (staged lib HAS them) yet verify_gtk failed - run 5 proved the
# build is GOOD and the killer is pipefail + grep -q: grep exits on match,
# nm dies SIGPIPE (141), pipefail returns 141. NEVER grep -q nm -D output
# under pipefail; use grep -E ... >/dev/null. (The run-4 @@Base theory was
# withdrawn: the symbols are BARE, no version suffix.) The diag below prints
# each symbol individually so a future failure is diagnosable from the log alone.
VH_SYMBOLS="gsk_composite_node_get_child gsk_composite_node_get_mask gsk_composite_node_get_operator gsk_composite_node_get_type gsk_composite_node_new gsk_porter_duff_get_type"

diag_symbols() { # $1 = label, $2 = .so path: per-symbol PRESENT/MISSING
	local label=$1 lib=$2 s
	echo "=== VH-DIAG $label: $lib ==="
	[ -f "$lib" ] || { echo "=== VH-DIAG $label: file missing: $lib ==="; return 1; }
	echo "=== VH-DIAG $label: sha256 $(sha256sum < "$lib" | cut -c1-64) ==="
	echo "=== VH-DIAG $label: raw nm -D gsk_composite/gsk_porter_duff lines ==="
	nm -D "$lib" | grep -E ' gsk_composite_node_| gsk_porter_duff_' || echo "=== VH-DIAG $label: NO composite/porter_duff symbols at all ==="
	local syms
	syms=$(nm -D "$lib")
	for s in $VH_SYMBOLS; do
		if printf '%s\n' "$syms" | grep -E " $s(@@[^[:space:]]+)?$" >/dev/null; then
			echo "=== VH-DIAG $label: PRESENT $s ==="
		else
			echo "=== VH-DIAG $label: MISSING $s ==="
		fi
	done
}

verify_gtk() {
	local lib missing="" s
	lib=$(gtk_lib)
	[ -n "$lib" ] || { echo "libgtk-4-1 not installed" >&2; return 1; }
	diag_symbols "installed" "$lib" || true
	# NOTE: do NOT use grep -q on nm -D output under pipefail (SIGPIPE trap,
	# runs 4-5). The (@@...)? suffix allowance is harmless; symbols are bare.
	# GTK-GATE (cold path): ALL SIX backport symbols must be present. The
	# old single-symbol check could not tell a partial build from a good one,
	# and this gate never runs at all on the cached-env path (see ci.sh
	# verify_env_gtk + bundle32.sh GTK-BUNDLE-GATE for those).
	# nm runs once and its output is kept: GNU grep stops at the first match when its output is /dev/null
	# (like -q), so `nm | grep >/dev/null` under pipefail failed with SIGPIPE from nm whenever the symbol was
	# found, and a good cold build was reported MISSING (seen in CI: nm listed all six).
	local syms
	syms=$(nm -D "$lib")
	for s in $VH_SYMBOLS; do
		printf '%s\n' "$syms" | grep -E " $s(@@[^[:space:]]+)?$" >/dev/null || missing="$missing $s"
	done
	if [ -n "$missing" ]; then
		echo "GTK-GATE: FAIL: $lib lacks:${missing}" >&2
		echo "=== VH-DIAG installed: readelf --dyn-syms fallback ===" >&2
		readelf --dyn-syms "$lib" 2>/dev/null | grep -E 'gsk_composite_node_|gsk_porter_duff_' >&2 || echo "=== VH-DIAG installed: readelf shows NO composite/porter_duff symbols ===" >&2
		return 1
	fi
	log "verified: $lib exports all six composite-node symbols"
	dpkg-query -W -f '${Package}=${Version}\n' $DEBS
}

install_debs() { # dir holding the 4 debs (globs are version-pinned so the
# libgtk-4-1-dbgsym package dpkg-buildpackage also produces is never matched)
	local d=$1
	# shellcheck disable=SC2086
	dpkg -i "$d"/libgtk-4-1_4.18.6+ds-2_*.deb "$d"/libgtk-4-dev_4.18.6+ds-2_*.deb \
		"$d"/libgtk-4-common_4.18.6+ds-2_*.deb "$d"/gir1.2-gtk-4.0_4.18.6+ds-2_*.deb
	# shellcheck disable=SC2086
	apt-mark hold $DEBS
	# The rebuilt files have the stock files' size and mtime (same version, same SOURCE_DATE_EPOCH from the
	# changelog: libgtk-4.so.1 is 10043772 bytes in both), and Docker's layer diff compares size + mtime: the
	# fresh image held the backport, but docker save left the files out of this layer, so every cached image
	# came back with stock GTK and failed the gate (a cold 12-18 min environment build on every run). A new
	# mtime puts them in the layer.
	# shellcheck disable=SC2086
	dpkg -L $DEBS | while read -r f; do [ -f "$f" ] && [ ! -L "$f" ] && touch "$f"; done
	echo "=== VH-DIAG installed: dpkg -L libgtk-4-1 ==="
	dpkg -L libgtk-4-1
	[ -n "${VH_STAGED_SHA:-}" ] && echo "=== VH-DIAG staged .so sha256 was $VH_STAGED_SHA (compare with installed sha above) ==="
	verify_gtk
}

# ---- cache hit: same patch, debs already built ----
if [ -f "$DEB_DIR/.patch-sha256" ] && [ "$(cat "$DEB_DIR/.patch-sha256")" = "$PATCH_SHA" ] \
	&& ls "$DEB_DIR"/libgtk-4-1_4.18.6+ds-2_*.deb >/dev/null 2>&1; then
	log "cache hit: patch $PATCH_SHA already built, installing cached debs"
	install_debs "$DEB_DIR"
	exit 0
fi

# ---- build from Debian source ----
log "building GTK 4.18.6+ds-2 + composite-node backport ($PATCH_SHA), jobs=$JOBS"
export DEBIAN_FRONTEND=noninteractive LC_ALL=C.UTF-8

# deb-src for the same snapshot env.sh uses (idempotent: skip if present).
# If the sources file is missing entirely (older container), write the
# deb lines too, exactly as env.sh does, so apt keeps working.
if [ ! -f /etc/apt/sources.list.d/debian.sources ]; then
	cat > /etc/apt/sources.list.d/debian.sources <<EOF
Types: deb
URIs: http://snapshot.debian.org/archive/debian/$SNAPSHOT
Suites: trixie trixie-updates
Components: main
Signed-By: /usr/share/keyrings/debian-archive-keyring.pgp

Types: deb
URIs: http://snapshot.debian.org/archive/debian-security/$SNAPSHOT
Suites: trixie-security
Components: main
Signed-By: /usr/share/keyrings/debian-archive-keyring.pgp
EOF
fi
if ! grep -q '^Types: deb-src' /etc/apt/sources.list.d/debian.sources 2>/dev/null; then
	cat >> /etc/apt/sources.list.d/debian.sources <<EOF

Types: deb-src
URIs: http://snapshot.debian.org/archive/debian/$SNAPSHOT
Suites: trixie trixie-updates
Components: main
Signed-By: /usr/share/keyrings/debian-archive-keyring.pgp
EOF
fi
apt-get update

# packages installed only for this build, so they can be removed after
dpkg-query -W -f '${Package}\n' | LC_ALL=C sort > /tmp/gtk-before.list

export DEB_BUILD_PROFILES="nocheck nodoc noinsttest"
export DEB_BUILD_OPTIONS="nocheck nodoc parallel=$JOBS"
apt-get build-dep -y --no-install-recommends gtk4

rm -rf /tmp/gtk-build && mkdir -p /tmp/gtk-build && cd /tmp/gtk-build
apt-get source gtk4=4.18.6+ds-2
[ -d gtk4-4.18.6+ds ] || { echo "apt-get source did not produce gtk-4.18.6" >&2; exit 1; }
cd gtk4-4.18.6+ds
patch -p1 --dry-run < "$PATCH" || { echo "backport patch does not apply" >&2; exit 1; }
patch -p1 --quiet < "$PATCH"
dpkg-buildpackage -b -uc -us
# VH-DIAG: the staged lib is what dh_makeshlibs checked; print its symbols
# now so a staged-vs-installed mismatch is visible in the log.
STAGED_LIB=$(echo debian/libgtk-4-1/usr/lib/*/libgtk-4.so.1)
diag_symbols "staged" "$STAGED_LIB" || true
VH_STAGED_SHA=$(sha256sum < "$STAGED_LIB" 2>/dev/null | cut -c1-64 || true)
export VH_STAGED_SHA
cd /tmp/gtk-build
ls libgtk-4-1_4.18.6+ds-2_*.deb libgtk-4-dev_4.18.6+ds-2_*.deb libgtk-4-common_4.18.6+ds-2_*.deb gir1.2-gtk-4.0_4.18.6+ds-2_*.deb

install_debs /tmp/gtk-build

# keep the debs + their hashes, keyed on the patch hash
cp /tmp/gtk-build/libgtk-4-1_4.18.6+ds-2_*.deb /tmp/gtk-build/libgtk-4-dev_4.18.6+ds-2_*.deb \
	/tmp/gtk-build/libgtk-4-common_4.18.6+ds-2_*.deb /tmp/gtk-build/gir1.2-gtk-4.0_4.18.6+ds-2_*.deb "$DEB_DIR/"
(cd "$DEB_DIR" && sha256sum libgtk-4-1_4.18.6+ds-2_*.deb libgtk-4-dev_4.18.6+ds-2_*.deb \
	libgtk-4-common_4.18.6+ds-2_*.deb gir1.2-gtk-4.0_4.18.6+ds-2_*.deb > SHA256SUMS)
echo "$PATCH_SHA" > "$DEB_DIR/.patch-sha256"
log "debs cached in $DEB_DIR:"
cat "$DEB_DIR/SHA256SUMS"

# remove the build-only packages again: restores the pre-build package set
# (the 4 rebuilt GTK packages were already installed before, so they are
# not in the newly-installed set)
dpkg-query -W -f '${Package}\n' | LC_ALL=C sort > /tmp/gtk-after.list
NEWPKGS=$(comm -13 /tmp/gtk-before.list /tmp/gtk-after.list | tr '\n' ' ')
if [ -n "$NEWPKGS" ]; then
	log "removing build-only packages: $NEWPKGS"
	# shellcheck disable=SC2086
	apt-get remove --purge -y $NEWPKGS || log "WARNING: some build-only packages not removed"
	apt-get autoremove --purge -y || true
fi
# the package-set record env.sh wrote is stale after the rebuild; refresh it
if [ -f /env/packages.lock ]; then
	{
		dpkg-query -W -f '${Package}:${Architecture}=${Version}\n' |
			sed -E 's/:(armel|all)=/=/' | LC_ALL=C sort > /tmp/gtk-have.lock
		LC_ALL=C sort /env/packages.lock > /tmp/gtk-want.lock
		diff /tmp/gtk-want.lock /tmp/gtk-have.lock || true
	} > /etc/atl32-env.diff
	log "package set vs packages.lock: $(grep -c '^[<>]' /etc/atl32-env.diff || true) differing lines (the 4 rebuilt GTK debs keep version 4.18.6+ds-2, so they do not appear)"
fi

apt-get clean
rm -rf /var/lib/apt/lists/* /tmp/gtk-build /tmp/gtk-before.list /tmp/gtk-after.list
log "done"
