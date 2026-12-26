#!/bin/bash
# Runs inside the atl32-env container (Dockerfile; debian trixie armel) under `setarch linux32`, one stage per call:
#   bash /w/build/build-in-container.sh <vixl|wolfssl|bionic|art|opensles|atl|dx|bmpfix>
# The stage functions are those of Oracle ~/atl/armhf/build-in-container.sh (verbatim copy in oracle/) with these
# changes: fresh checkouts of the exact commits of pins.env, the deps/jdk stages live in the Dockerfile, JOBS=nproc,
# the patch set (/w/patchset/<comp>/*.patch) is applied after the Oracle patches, and mtimes are fixed so a
# restored build directory (cache) rebuilds only what the patch set touches. dx and bmpfix are post32.sh's container
# parts (StubGen runs on the runner host, see ci.sh).
# Mounts: /w/build = build/32 (ro), /w/patches/oracle32 (ro), /w/{src,patchset,cache,logs,out,tmp}, /tmp/atl32 = prefix.
set -euo pipefail
W=/w
B=$W/build
OP=$W/patches/oracle32
. "$B/versions.env"
. "$B/pins.env"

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
JOBS=${JOBS:-$(nproc)}
# every patched source gets this mtime (older than any cached object), see src_checkout
T0=946684800 # 2000-01-01

log() { echo "[$(date -u +%H:%M:%S)] $*"; }

apply_dir() { # dir label patches...
	local d=$1 label=$2 p; shift 2
	for p in "$@"; do
		[ -f "$p" ] || continue
		log "apply $label$(basename "$p")"
		git -C "$d" apply --whitespace=nowarn "$p"
	done
}

# same order as Oracle's apply_patches: NNN-<comp>-*.patch, webosatl/<comp>/, after/<comp>/; then the patch set
apply_patches() { # comp dir
	local comp=$1 d=$2
	apply_dir "$d" "" "$OP"/[0-9][0-9][0-9]-"$comp"-*.patch
	apply_dir "$d" "webosatl/" "$OP"/webosatl/"$comp"/*.patch
	apply_dir "$d" "after/" "$OP"/after/"$comp"/*.patch
	apply_dir "$d" "patchset/" "$W"/patchset/"$comp"/*.patch
}

srcfp() { # dir: "<sha256> <path>" of every file that differs from the checked-out commit (build dirs excluded)
	(cd "$1" && git status --porcelain -uall | cut -c4- | grep -v '^build/\|^out/' | LC_ALL=C sort | while read -r f; do
		[ -f "$f" ] && echo "$(sha256sum "$f" | cut -c1-64) $f"
	done) || true
}

# src_checkout name url mode pin rev comp: clone, check that the Oracle pin (tag/date) still gives rev, check out
# rev, patch, set every source mtime to T0, then unpack the cached build directory (/w/cache/<comp>-bld.tar) if the
# runner restored one. The cache holds the source fingerprint it was built from (.atl32-src.fp); every file whose
# patched content differs from it (Oracle patches or another patch set) gets mtime "now", so make/ninja rebuild
# exactly what depends on it.
src_checkout() {
	local name=$1 url=$2 mode=$3 pin=$4 rev=$5 comp=$6 d=$W/src/$1 r
	git config --global --get-all safe.directory | grep -qx '\*' || git config --global --add safe.directory '*'
	rm -rf "$d"
	if [ "$mode" = tag ]; then
		git clone -q --filter=blob:none --branch "$pin" "$url" "$d"
		r=$(git -C "$d" rev-parse HEAD)
	else
		git clone -q --filter=blob:none --no-checkout "$url" "$d"
		case $mode in
			date) r=$(git -C "$d" rev-list -1 --before="$pin" origin/HEAD) ;;
			*) r=$(git -C "$d" rev-parse "$pin^{commit}") ;;
		esac
	fi
	[ "$r" = "$rev" ] || log "WARNING: $name: $mode pin $pin gives $r today, building the recorded $rev"
	git -C "$d" -c advice.detachedHead=false checkout -q -f --detach "$rev"
	log "$name @ $rev"
	apply_patches "$comp" "$d"
	find "$d" -path "$d/.git" -prune -o -exec touch -h -d "@$T0" {} +
	srcfp "$d" > "$W/src/$name.fp"
	if [ -f "$W/cache/$comp-bld.tar" ]; then
		log "restore cached build directory ($comp-bld.tar, $(du -h "$W/cache/$comp-bld.tar" | cut -f1))"
		tar -xf "$W/cache/$comp-bld.tar" -C "$d"
		rm -f "$W/cache/$comp-bld.tar"
		# javac and ant keep the class files of a deleted source, and they would go into the jar again: the jars
		# are made anew, the native objects are kept
		[ ! -d "$d/build" ] || find "$d/build" -type f \( -name '*.class' -o -name '*.jar' \) -delete
		if [ -f "$d/.atl32-src.fp" ]; then
			comm -3 <(LC_ALL=C sort "$d/.atl32-src.fp") <(LC_ALL=C sort "$W/src/$name.fp") | sed 's/^\t//' | cut -d' ' -f2- | LC_ALL=C sort -u > "$W/src/$name.touch"
			log "sources that differ from the cached build: $(wc -l < "$W/src/$name.touch")"
			sed 's/^/  /' "$W/src/$name.touch" | head -50 || true  # head may close the pipe early; ignore the SIGPIPE status
			while read -r f; do [ -e "$d/$f" ] && touch -h "$d/$f"; done < "$W/src/$name.touch"
			rm -f "$d/.atl32-src.fp"
		else
			log "WARNING: cached build has no source fingerprint"
		fi
	fi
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

stage_vixl() {
	src_checkout vixl "$VIXL_URL" tag "$VIXL_TAG" "$VIXL_REV" vixl
	meson_build "$SRC" -Dsimulator=none
}

stage_wolfssl() {
	src_checkout wolfssl "$WOLFSSL_URL" tag "$WOLFSSL_TAG" "$WOLFSSL_REV" wolfssl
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
	src_checkout bionic_translation "$ATL_SOURCE/bionic_translation.git" rev "$BIONIC_COMMIT" "$BIONIC_REV" bionic
	meson_build "$SRC"
}

stage_art() {
	src_checkout art_standalone "$ATL_SOURCE/art_standalone.git" date "$DEP_BEFORE" "$ART_REV" art
	cd "$SRC"
	export CPATH="$P/include:$P/include/vixl"
	# The art make runs dx on the Temurin 8 aarch32 JVM, which sometimes dies with SIGSEGV (run 41152632306:
	# core-all-hostdex); make again redoes only the targets that failed
	local a
	for a in 1 2 3; do
		# drop the crash files of a failed attempt (the JVM core dump is hundreds of MB of runner disk)
		find . -maxdepth 1 -type f \( -name core -o -name 'core.[0-9]*' -o -name 'hs_err_pid*.log' \) -delete
		LD_LIBRARY_PATH="$P/lib:$P/lib/art${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" make -k ARCH=arm ____PREFIX="$P" ____LIBDIR=lib -j"$JOBS" && break
		[ "$a" = 3 ] && { echo "art: make failed 3 times"; exit 1; }
		echo "art: make attempt $a failed, retrying"
	done
	make ARCH=arm ____PREFIX="$P" ____INSTALL_ETC="$P/etc" ____LIBDIR=lib install
	# Oracle's prefix also has framework/dx.jar (copied by hand on 2026-10-13, identical to lib/java/dx.jar): the
	# dx wrapper looks for <prefix>/framework/dx.jar, ATL's meson build runs dx, and bundle32.sh ships framework/
	install -D -m 644 "$P/lib/java/dx.jar" "$P/framework/dx.jar"
}

stage_opensles() {
	src_checkout libopensles-standalone "$ATL_SOURCE/libopensles-standalone.git" date "$DEP_BEFORE" "$OPENSLES_REV" opensles
	meson_build "$SRC"
}

stage_atl() {
	src_checkout android_translation_layer "$ATL_SOURCE/android_translation_layer.git" rev "$ATL_COMMIT" "$ATL_REV" atl
	meson_build "$SRC"
	# StubGen input (post32.sh: $HAX); kept next to the prefix so it is part of the atl install cache
	install -m 644 "$SRC/build/src/api-impl/hax.jar" /tmp/atl32/hax.jar
}

# post32.sh, container part 1: dx of the StubGen output (/w/tmp/hax-full.jar, made on the host), into ATL's dex dir
stage_dx() {
	local DEX=$P/lib/java/dex/android_translation_layer
	rm -f "$W/tmp/api-impl-full.jar"
	PATH=/tmp/atl32/atl/bin:/opt/jdk8/bin:$PATH JAVA_TOOL_OPTIONS=-Xmx1536m \
		dx --dex --output="$W/tmp/api-impl-full.jar" "$W/tmp/hax-full.jar"
	install -m 644 "$W/tmp/api-impl-full.jar" "$DEX/api-impl.jar"
	ls -la "$DEX/api-impl.jar"
}

# post32.sh, container part 2: libatlbmpfix.so (armv7 softfp, static image libs) into ATL's natives dir
stage_bmpfix() {
	local DEX=$P/lib/java/dex/android_translation_layer L=/usr/lib/arm-linux-gnueabi
	rm -rf "$W/tmp/bmpfix" && mkdir -p "$W/tmp/bmpfix" && cd "$W/tmp/bmpfix"
	cp "$B/bmpfix/atlbmpfix.c" .
	gcc -O2 -march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=softfp -Wall -Wextra -Wno-unused-parameter -shared -fPIC \
		-fvisibility=hidden -I/w/src/art_standalone/libnativehelper/include/nativehelper -o libatlbmpfix.so atlbmpfix.c \
		$L/libjpeg.a $L/libwebp.a $L/libsharpyuv.a $L/libpng16.a $L/libz.a -lm -ldl -lpthread -Wl,--exclude-libs,ALL \
		-Wl,-z,noexecstack
	strip --strip-unneeded libatlbmpfix.so
	mkdir -p "$DEX/natives"
	install -m 755 libatlbmpfix.so "$DEX/natives/libatlbmpfix.so"
	file "$DEX/natives/libatlbmpfix.so"
}

case ${1:-} in
	vixl|wolfssl|bionic|art|opensles|atl|dx|bmpfix)
		log "stage $1 start (uname -m: $(uname -m), arch: $(dpkg --print-architecture), jobs: $JOBS)"
		"stage_$1"
		log "stage $1 done" ;;
	*) echo "usage: $0 <vixl|wolfssl|bionic|art|opensles|atl|dx|bmpfix>" >&2; exit 2 ;;
esac
