#!/bin/bash
# Runs inside the atl32-build container (debian:trixie-slim, linux/arm/v5 = armel)
# under `setarch linux32`. Builds the 32-bit ATL stack into P=/tmp/atl32/atl.
# Usage: bash /w/build-in-container.sh [all|<stage>...]
#   stages: deps jdk vixl wolfssl bionic art opensles atl
#   (gtk is opt-in: bash /w/build-in-container.sh gtk -- stage build/32/gtk/
#   at /w/gtk/ first; it runs build-gtk.sh with debs cached in /w/cache/gtk-debs.
#   Untested on Oracle: written while / was 99% full; needs several GB free.)
# Each stage: skipped if /w/stamps/<stage>.done exists, logs to /w/logs/<stage>.log,
# prints `STAGE <name> OK|FAILED|SKIP` on stdout.
set -euo pipefail

STAGES="deps jdk vixl wolfssl bionic art opensles atl"
W=/w
. "$W/versions.env"

export P=/tmp/atl32/atl
export JAVA_HOME=/opt/jdk8
export PATH="$P/bin:$JAVA_HOME/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"
export JAVA_TOOL_OPTIONS=-Xmx2048m
export CFLAGS="-O2 -march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=softfp"
export CXXFLAGS="$CFLAGS"
export PKG_CONFIG_PATH="$P/lib/pkgconfig"
export CPATH="$P/include"
export LIBRARY_PATH="$P/lib"
export LDFLAGS="-L$P/lib -Wl,-rpath-link,$P/lib:$P/lib/art"
export DEBIAN_FRONTEND=noninteractive
export LC_ALL=C.UTF-8
JOBS=4

log() { echo "[$(date -u +%H:%M:%S)] $*"; }

# ---------- helpers ----------

record_version() { # name rev url
	mkdir -p "$W/out"
	touch "$W/out/VERSION"
	grep -v "^$1 " "$W/out/VERSION" > "$W/out/VERSION.tmp" || true
	echo "$1 $2 $3" >> "$W/out/VERSION.tmp"
	mv "$W/out/VERSION.tmp" "$W/out/VERSION"
}

apply_patches() { # comp dir
	local comp=$1 d=$2 p b
	touch "$d/.git/atl32-applied"
	for p in "$W"/patches/[0-9][0-9][0-9]-"$comp"-*.patch; do
		[ -f "$p" ] || continue
		b=$(basename "$p")
		if grep -qx "$b" "$d/.git/atl32-applied"; then continue; fi
		log "apply $b"
		git -C "$d" apply --whitespace=nowarn "$p"
		echo "$b" >> "$d/.git/atl32-applied"
	done
	# then the WebOS-ATL series (staged by build-oracle.sh into /w/patches/webosatl/<comp>/, numeric order), then
	# the 32-bit fixes on top of it (/w/patches/after/<comp>/, from runtime-build/patches/oracle32/after/<comp>/)
	for p in "$W"/patches/webosatl/"$comp"/*.patch "$W"/patches/after/"$comp"/*.patch; do
		[ -f "$p" ] || continue
		b=$(basename "$(dirname "$(dirname "$p")")")/$(basename "$p")
		if grep -qx "$b" "$d/.git/atl32-applied"; then continue; fi
		log "apply $b"
		git -C "$d" apply --whitespace=nowarn "$p"
		echo "$b" >> "$d/.git/atl32-applied"
	done
}

# src_checkout name url mode pin comp
#   mode: tag (clone --branch pin) | date (last commit before pin) | rev (commit-ish)
src_checkout() {
	local name=$1 url=$2 mode=$3 pin=$4 comp=$5 d=$W/src/$1 rev
	# /w/src may be pre-cloned on the host (uid 1000); container git runs as root
	git config --global --get-all safe.directory | grep -qx '\*' || git config --global --add safe.directory '*'
	if [ ! -d "$d/.git" ]; then
		rm -rf "$d"
		if [ "$mode" = tag ]; then
			git clone -q --filter=blob:none --branch "$pin" "$url" "$d"
		else
			git clone -q --filter=blob:none "$url" "$d"
		fi
	fi
	# a rev pin that changed in versions.env: fresh checkout of the new commit (keeps build/), patches again
	if [ "$mode" = rev ] && [ -f "$d/.git/atl32-rev" ] &&
		[ "$(cat "$d/.git/atl32-rev")" != "$(git -C "$d" rev-parse "$pin^{commit}")" ]; then
		log "$name: pin changed $(cat "$d/.git/atl32-rev") -> $pin"
		git -C "$d" -c advice.detachedHead=false checkout -q -f --detach "$pin"
		git -C "$d" clean -q -fdx -e build -e out
		rm -f "$d/.git/atl32-rev" "$d/.git/atl32-applied"
	fi
	if [ -f "$d/.git/atl32-rev" ]; then
		rev=$(cat "$d/.git/atl32-rev")
	else
		case $mode in
			date) rev=$(git -C "$d" rev-list -1 --before="$pin" origin/HEAD) ;;
			*) rev=$(git -C "$d" rev-parse "$pin^{commit}") ;;
		esac
		git -C "$d" -c advice.detachedHead=false checkout -q --detach "$rev"
		echo "$rev" > "$d/.git/atl32-rev"
	fi
	log "$name @ $rev"
	record_version "$name" "$rev" "$url"
	apply_patches "$comp" "$d"
	SRC=$d
}

meson_build() { # dir [meson args...]
	local d=$1; shift
	cd "$d"
	if ls subprojects/*.wrap >/dev/null 2>&1; then meson subprojects download; fi
	if [ ! -f build/build.ninja ]; then
		meson setup build --prefix="$P" --libdir=lib --buildtype=release "$@"
	fi
	meson compile -C build -j "$JOBS"
	meson install -C build
}

# ---------- stages ----------

stage_deps() {
	local req opt have=() miss=() p
	req="build-essential git meson ninja-build pkg-config cmake python3 python-is-python3 zip unzip curl
ca-certificates autoconf automake libtool patchelf squashfs-tools file util-linux
libasound2-dev libavcodec-dev libswscale-dev libcap-dev libdrm-dev libglib2.0-dev libglib2.0-bin
libgtk-4-dev libgudev-1.0-dev libopenxr-dev libportal-dev libsqlite3-dev libwebkitgtk-6.0-dev
libsecret-1-dev libvulkan-dev libegl-dev libgles-dev libgl-dev libwayland-dev wayland-protocols
libbsd-dev libunwind-dev libelf-dev libicu-dev libssl-dev libexpat1-dev liblz4-dev liblzma-dev
libpng-dev zlib1g-dev libfontconfig-dev libselinux1-dev libwebp-dev
libegl-mesa0 libgl1-mesa-dri mesa-libgallium libgbm1 libwayland-egl1 fonts-dejavu-core"
	opt="librsvg2-common-free librsvg2-common libgtk4-layer-shell-dev libsdl2-dev libsndfile1-dev
libpipewire-0.3-dev libgraphene-1.0-dev libxkbcommon-dev glslang-tools"
	dpkg --add-architecture armhf
	apt-get update
	for p in $req; do
		if apt-cache show "$p" >/dev/null 2>&1; then have+=("$p"); else miss+=("$p"); fi
	done
	[ ${#miss[@]} -eq 0 ] || log "WARNING: required packages not in archive: ${miss[*]}"
	apt-get install -y --no-install-recommends "${have[@]}"
	for p in $opt; do
		apt-get install -y --no-install-recommends "$p" || log "optional package skipped: $p"
	done
	# multiarch armhf libc for the Temurin 8 arm32 (armhf) JVM
	apt-get install -y --no-install-recommends libc6:armhf zlib1g:armhf
	# armel has no valgrind; ART only needs its (arch-independent) headers
	rm -rf /tmp/vg && mkdir -p /tmp/vg && cd /tmp/vg
	apt-get download valgrind:armhf
	dpkg -x valgrind_*.deb root
	cp -r root/usr/include/valgrind /usr/include/
	test -f /usr/include/valgrind/valgrind.h
	dpkg --print-architecture
	uname -m
}

stage_jdk() {
	# runtime libs of the armhf JVM (libjvm needs libatomic.so.1)
	apt-get install -y --no-install-recommends libc6:armhf zlib1g:armhf libatomic1:armhf libstdc++6:armhf
	rm -rf /opt/jdk8 /tmp/jdk8.tgz && mkdir -p /opt/jdk8
	curl -fL --retry 3 -o /tmp/jdk8.tgz "$TEMURIN8_URL"
	tar -xzf /tmp/jdk8.tgz -C /opt/jdk8 --strip-components=1
	rm -f /tmp/jdk8.tgz
	/opt/jdk8/bin/java -version
	/opt/jdk8/bin/javac -version
}

stage_vixl() {
	src_checkout vixl "$VIXL_URL" tag "$VIXL_TAG" vixl
	meson_build "$SRC" -Dsimulator=none
}

stage_wolfssl() {
	src_checkout wolfssl "$WOLFSSL_URL" tag "$WOLFSSL_TAG" wolfssl
	cd "$SRC"
	if [ ! -f Makefile ]; then
		./autogen.sh
		./configure \
			--build=arm-linux-gnueabi     \
			--prefix="$P"                 \
			--libdir="$P/lib"             \
			--sysconfdir="$P/etc"         \
			--mandir="$P/share/man"       \
			--localstatedir=/var          \
			--enable-shared               \
			--enable-static               \
			--enable-reproducible-build   \
			--disable-opensslall          \
			--disable-opensslextra        \
			--enable-aescbc-length-checks \
			--enable-curve25519           \
			--enable-ed25519              \
			--enable-ed25519-stream       \
			--disable-oldtls              \
			--enable-base64encode         \
			--enable-tlsx                 \
			--enable-scrypt               \
			--disable-examples            \
			--enable-keygen               \
			--enable-wolfssh              \
			--enable-jni
	fi
	make -j"$JOBS"
	make install
}

stage_bionic() {
	src_checkout bionic_translation "$ATL_SOURCE/bionic_translation.git" rev "$BIONIC_COMMIT" bionic
	meson_build "$SRC"
}

stage_art() {
	src_checkout art_standalone "$ATL_SOURCE/art_standalone.git" date "$DEP_BEFORE" art
	cd "$SRC"
	# art hardcodes -I/usr/include/vixl; our vixl lives in $P/include/vixl
	export CPATH="$P/include:$P/include/vixl"
	# -k: on failure, report every broken object in one pass (STOP rule budget)
	LD_LIBRARY_PATH="$P/lib:$P/lib/art${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" make -k ARCH=arm ____PREFIX="$P" ____LIBDIR=lib -j"$JOBS"
	make ARCH=arm ____PREFIX="$P" ____INSTALL_ETC="$P/etc" ____LIBDIR=lib install
}

stage_opensles() {
	src_checkout libopensles-standalone "$ATL_SOURCE/libopensles-standalone.git" date "$DEP_BEFORE" opensles
	meson_build "$SRC"
}

stage_atl() {
	src_checkout android_translation_layer "$ATL_SOURCE/android_translation_layer.git" rev "$ATL_COMMIT" atl
	meson_build "$SRC"
}

stage_gtk() {
	# Opt-in only (NOT in STAGES, so `all` never runs it): rebuild GTK
	# 4.18.6+ds-2 with the composite-node backport and install + hold the
	# debs. Same script the CI env image runs (build/32/gtk/build-gtk.sh);
	# stage that directory at /w/gtk/ first. Debs are cached in
	# /w/cache/gtk-debs keyed on the patch hash, so a rerun with an
	# unchanged patch just reinstalls them.
	[ -x /w/gtk/build-gtk.sh ] || { echo "/w/gtk/build-gtk.sh missing: stage build/32/gtk/ at /w/gtk/ first" >&2; return 1; }
	GTK_DEB_DIR=/w/cache/gtk-debs bash /w/gtk/build-gtk.sh
}

# ---------- driver ----------

# Everything runs from main(), called on the last line, so re-syncing this file
# while a build is running cannot change what the running driver executes.
main() {
	if [ "${1:-}" = __run ]; then
		shift
		log "stage $1 start (uname -m: $(uname -m), arch: $(dpkg --print-architecture))"
		"stage_$1"
		log "stage $1 done"
		return 0
	fi

	[ $# -gt 0 ] || set -- all
	[ "$1" != all ] || set -- $STAGES
	mkdir -p "$W/stamps" "$W/logs" "$W/out" "$P"
	local s t0
	for s in "$@"; do
		case " $STAGES gtk " in *" $s "*) ;; *) echo "unknown stage: $s" >&2; return 2 ;; esac
		if [ -f "$W/stamps/$s.done" ]; then echo "STAGE $s SKIP"; continue; fi
		t0=$(date +%s)
		echo "[$(date -u +%FT%TZ)] STAGE $s START"
		if bash "$0" __run "$s" > "$W/logs/$s.log" 2>&1; then
			echo "$(( $(date +%s) - t0 ))s" > "$W/stamps/$s.done"
			echo "STAGE $s OK ($(( $(date +%s) - t0 ))s)"
		else
			echo "STAGE $s FAILED ($(( $(date +%s) - t0 ))s) - see /w/logs/$s.log"
			return 1
		fi
	done
	echo "[$(date -u +%FT%TZ)] BUILD DONE: $*"
}
main "$@"; exit $?
