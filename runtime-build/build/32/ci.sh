#!/bin/bash
# build/32/ci.sh: runner side of .github/workflows/atl-build32.yml (run as root: sudo -E).
#   ci.sh env                      load the cached atl32-env image ($D/cache/env.tar.zst) or build it (Dockerfile)
#   ci.sh plan <patchset checkout> fill $D/patchset/<comp>/, write the cache keys and build decisions to GITHUB_OUTPUT
#   ci.sh comp <comp> <inst hit>   restore <comp>'s install cache into the prefix, or build the stage and cache it
#   ci.sh pack <comp>              tar <comp>'s build directory (+ source fingerprint) for the Actions cache
#   ci.sh post <asset>             post32.sh (StubGen, dx, libatlbmpfix.so), bundle32.sh, bootimage32.sh -> <asset>
# Components, in build order: vixl wolfssl bionic art opensles atl (see README.md).
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$H/../.." && pwd)
D=${D:-${RUNNER_TEMP:-/tmp}/a32}
C=$D/cache
IMG=atl32-env
COMPS="vixl wolfssl bionic art opensles atl"
OUT=${GITHUB_OUTPUT:-/dev/null}
. "$H/versions.env"
. "$H/pins.env"
log() { echo "[ci32 $(date -u +%T)] $*"; }
mkdir -p "$D"/{src,patchset,cache,tmp,out,stage,logs}
chmod 777 "$D" "$C" # actions/cache (runner user) restores into and saves from $C

src_of() { case $1 in vixl) echo vixl ;; wolfssl) echo wolfssl ;; bionic) echo bionic_translation ;;
	art) echo art_standalone ;; opensles) echo libopensles-standalone ;; atl) echo android_translation_layer ;; esac; }
rev_of() { case $1 in vixl) echo "$VIXL_REV" ;; wolfssl) echo "$WOLFSSL_REV" ;; bionic) echo "$BIONIC_REV" ;;
	art) echo "$ART_REV" ;; opensles) echo "$OPENSLES_REV" ;; atl) echo "$ATL_REV" ;; esac; }
# install-time inputs: a component is rebuilt when one of these changed
deps_of() { case $1 in art) echo "vixl wolfssl" ;; opensles) echo art ;; atl) echo "bionic art opensles" ;; esac; }
# build directory kept in the Actions cache (wolfssl builds in-tree in 80 s: not cached)
bld_of() { case $1 in art) echo "out art-standalone.pc" ;; wolfssl) ;; *) echo build ;; esac; }
# patch-set folder names: the short name or the upstream repository name
canon() { case $1 in vixl) echo vixl ;; wolfssl) echo wolfssl ;; bionic|bionic_translation) echo bionic ;;
	art|art_standalone|libcore) echo art ;; opensles|libopensles-standalone) echo opensles ;;
	atl|android_translation_layer) echo atl ;; *) return 1 ;; esac; }
oracle_patches() { # the Oracle patches build-in-container.sh applies to <comp>, in order
	local p
	for p in "$REPO"/patches/oracle32/[0-9][0-9][0-9]-"$1"-*.patch "$REPO"/patches/oracle32/webosatl/"$1"/*.patch \
		"$REPO"/patches/oracle32/after/"$1"/*.patch; do
		[ -f "$p" ] && echo "$p"
	done
	return 0
}
# the GTK backport patch + build script are part of the env image too: a
# changed patch must rebuild the image (and hence GTK), a cached image
# must never serve a stale patch.
# ci.sh itself is hashed too, so a change to the post-restore gate
# (verify_env_gtk) also forces a cold env build; never drop ci.sh from
# envhash() or the gate can go stale while the cache lives on.
envhash() { cat "$H/Dockerfile" "$H/env.sh" "$H/packages.lock" "$H/gtk/zz-gsk-composite-node-backport.patch" "$H/gtk/build-gtk.sh" "$H/ci.sh" | sha256sum | cut -c1-12; }

dock() {
	docker run --rm --platform linux/arm/v5 -e JOBS \
		-v "$H":/w/build:ro -v "$REPO/patches/oracle32":/w/patches/oracle32:ro -v "$H/runtime32":/w/runtime32:ro \
		-v "$D/src":/w/src -v "$D/patchset":/w/patchset:ro -v "$C":/w/cache -v "$D/tmp":/w/tmp -v "$D/out":/w/out \
		-v "$D/stage":/tmp/atl32 "$IMG" setarch linux32 "$@"
}

# GTK-ENV-GATE (cached path): the env image MUST carry the backported
# libgtk. Run 7 (45997994775) and envcheck (46137564234) restored a cached
# env holding STOCK GTK and went GREEN - build-gtk.sh's verify_gtk never
# runs on the cached path, so this check runs after EVERY env load/build,
# before any component builds. binutils (nm) is in packages.lock, so nm
# exists in the env image. Fails the run on any missing symbol.
verify_env_gtk() {
	docker run --rm --platform linux/arm/v5 "$IMG" setarch linux32 sh -c '
		set -e
		lib=$(dpkg -L libgtk-4-1 2>/dev/null | grep "/libgtk-4.so.1$" | head -1)
		[ -n "$lib" ] || { echo "GTK-ENV-GATE: FAIL: libgtk-4-1 not installed in env image" >&2; exit 1; }
		echo "GTK-ENV-GATE: $lib sha256 $(sha256sum < "$lib" | cut -c1-64)"
		missing=0
		for s in gsk_composite_node_new gsk_composite_node_get_type gsk_composite_node_get_child gsk_composite_node_get_mask gsk_composite_node_get_operator gsk_porter_duff_get_type; do
			if nm -D "$lib" | grep -E " $s(@@[^[:space:]]+)?$" >/dev/null; then
				echo "GTK-ENV-GATE: PRESENT $s"
			else
				echo "GTK-ENV-GATE: MISSING $s" >&2
				missing=1
			fi
		done
		[ "$missing" = 0 ] || { echo "GTK-ENV-GATE: FAIL: env image libgtk lacks composite-node symbols (stock GTK in cache? delete the stale env entry and rebuild cold)" >&2; exit 1; }
		echo "GTK-ENV-GATE: PASS: all six composite-node symbols present"'
}

cmd_env() {
	local t0=$SECONDS
	if [ -f "$C/env.tar.zst" ]; then
		zstd -dc "$C/env.tar.zst" | docker load
		log "env image loaded from the cache in $((SECONDS - t0)) s"
		# A restored env image has held stock GTK although the run that saved it passed the gate
		# (seen in CI: a restored entry had libgtk 664cfa7e instead of f7e8681a).
		# Such an image is rebuilt cold instead of failing the run; the cached entry stays as it is
		# (delete it through the API to stop paying for the cold build on every run).
		if ! verify_env_gtk; then
			log "cached env image fails the GTK gate: rebuilding it cold"
			docker rmi -f "$IMG" >/dev/null 2>&1 || true
			rm -f "$C/env.tar.zst"
		fi
	fi
	if [ -f "$C/env.tar.zst" ]; then
		echo "built=false" >> "$OUT"
	else
		t0=$SECONDS
		docker build --platform linux/arm/v5 -t "$IMG" "$H" 2>&1 | tee "$D/logs/env.log"
		docker save "$IMG" | zstd -T0 -3 -o "$C/env.tar.zst"
		log "env image built in $((SECONDS - t0)) s ($(du -h "$C/env.tar.zst" | cut -f1) compressed)"
		echo "built=true" >> "$OUT"
	fi
	docker run --rm --platform linux/arm/v5 "$IMG" setarch linux32 sh -c \
		'uname -m; dpkg --print-architecture; /opt/jdk8/bin/java -version 2>&1 | head -1; echo "package diff vs atl32-build: $(grep -c "^[<>]" /etc/atl32-env.diff || true) lines"; cat /etc/atl32-env.diff'
	verify_env_gtk
}

cmd_plan() {
	local ps=${1:-} rebuild=${REBUILD:-auto} f c dir envh scripth h force usebld r
	declare -A IH
	rm -rf "$D/patchset" && mkdir -p "$D/patchset"
	if [ -n "$ps" ] && [ -d "$ps/patchset" ]; then
		for dir in "$ps"/patchset/*/; do
			[ -d "$dir" ] || continue
			c=$(canon "$(basename "$dir")") || { echo "::error::patchset/$(basename "$dir"): unknown component (see build/32/README.md)"; exit 1; }
			mkdir -p "$D/patchset/$c"
			cp "$dir"*.patch "$D/patchset/$c/"
		done
	fi
	log "patch set: $(cd "$D/patchset" && find . -name '*.patch' | sort | tr '\n' ' ')"
	case $rebuild in
		auto|all) ;;
		*) for r in ${rebuild//,/ }; do canon "$r" >/dev/null || { echo "::error::rebuild: unknown component $r"; exit 1; }; done ;;
	esac
	envh=$(envhash)
	scripth=$(sha256sum < "$H/build-in-container.sh" | cut -c1-12)
	echo "env_key=atl32-env-$(grep -o 'SNAPSHOT=[0-9TZ]*' "$H/Dockerfile" | cut -d= -f2)-$envh" >> "$OUT"
	for c in $COMPS; do
		h=$({ echo "$envh $scripth $(rev_of "$c")"
			for f in $(oracle_patches "$c") "$D"/patchset/"$c"/*.patch; do [ -f "$f" ] && sha256sum < "$f"; done
			for f in $(deps_of "$c"); do echo "${IH[$f]}"; done; } | sha256sum | cut -c1-16)
		IH[$c]=$h
		force=false
		[ "$rebuild" = all ] && force=true
		for r in ${rebuild//,/ }; do [ "$(canon "$r" 2>/dev/null)" = "$c" ] && force=true; done
		usebld=false
		[ "$rebuild" != all ] && [ -n "$(bld_of "$c")" ] && usebld=true
		{
			echo "${c}_inst=atl32-$c-$(rev_of "$c")-inst-$h"
			echo "${c}_bldp=atl32-$c-$(rev_of "$c")-bld-$envh-"
			echo "${c}_bld=atl32-$c-$(rev_of "$c")-bld-$envh-${GITHUB_RUN_ID:-0}-${GITHUB_RUN_ATTEMPT:-1}"
			echo "${c}_force=$force"
			echo "${c}_usebld=$usebld"
			echo "${c}_cachebld=$([ -n "$(bld_of "$c")" ] && echo true || echo false)"
		} | tee -a "$OUT"
	done
}

plist() { (cd "$D/stage" && find . -mindepth 1 -printf '%P\t%y\t%s\t%T@\n' | sort); }

cmd_comp() {
	local c=$1 hit=${2:-} s t0=$SECONDS n
	s=$(src_of "$c")
	if [ "$hit" = true ] && [ -f "$C/$c-inst.tar" ]; then
		tar -xpf "$C/$c-inst.tar" -C "$D/stage"
		log "$c: install cache hit, $(tar -tf "$C/$c-inst.tar" | wc -l) entries restored, not rebuilt"
		echo "built=false" >> "$OUT"
		return 0
	fi
	echo "started=true" >> "$OUT"
	plist > "$D/tmp/$c.before"
	dock bash /w/build/build-in-container.sh "$c" 2>&1 | tee "$D/logs/$c.log"
	plist > "$D/tmp/$c.after"
	comm -13 "$D/tmp/$c.before" "$D/tmp/$c.after" | cut -f1 > "$D/tmp/$c.paths"
	tar -C "$D/stage" --no-recursion -cpf "$C/$c-inst.tar" -T "$D/tmp/$c.paths"
	n=$(wc -l < "$D/tmp/$c.paths")
	log "$c: built in $((SECONDS - t0)) s, $n prefix entries installed -> $c-inst.tar ($(du -h "$C/$c-inst.tar" | cut -f1))"
	# patched sources vs Oracle's tree (oracle/src-fingerprint.txt, read from ~/atl/armhf/src)
	if [ -z "$(ls "$D/patchset/$c" 2>/dev/null)" ]; then
		if diff <(awk -v n="$s" '$1 == n && $3 != "art-standalone.pc" { print $2, $3 }' "$H/oracle/src-fingerprint.txt" | LC_ALL=C sort) \
			<(LC_ALL=C sort "$D/src/$s.fp") > "$D/tmp/$c.fpdiff"; then
			log "$c: patched sources identical to Oracle ~/atl/armhf/src/$s ($(wc -l < "$D/src/$s.fp") changed files)"
		else
			log "$c: patched sources differ from Oracle:"; cat "$D/tmp/$c.fpdiff"
		fi
	fi
	{ echo "built=true"; echo "seconds=$((SECONDS - t0))"; } >> "$OUT"
}

cmd_pack() { # comp [outcome of the build step]
	local c=$1 ok=${2:-success} s t0=$SECONDS
	s=$(src_of "$c")
	[ -d "$D/src/$s" ] && [ -f "$D/src/$s.fp" ] || { log "$c: no source tree, nothing to pack"; return 0; }
	if [ "$ok" = success ] || [ ! -f "$D/src/$s.touch" ]; then
		cp "$D/src/$s.fp" "$D/src/$s/.atl32-src.fp"
	else
		# failed incremental build: the files it had to recompile may have stale objects, so the next restore must
		# touch them again (fingerprint entry "dirty")
		awk 'NR == FNR { t[$0] = 1; next } { p = substr($0, 66); print (p in t ? "dirty " p : $0) }' \
			"$D/src/$s.touch" "$D/src/$s.fp" > "$D/src/$s/.atl32-src.fp"
		log "$c: build failed, $(wc -l < "$D/src/$s.touch") files marked dirty in the cached fingerprint"
	fi
	# shellcheck disable=SC2046
	(cd "$D/src/$s" && tar -cf "$C/$c-bld.tar" .atl32-src.fp $(for b in $(bld_of "$c"); do [ -e "$b" ] && echo "$b"; done))
	log "$c: build directory packed in $((SECONDS - t0)) s ($(du -h "$C/$c-bld.tar" | cut -f1))"
}

fetch() { # url sha256 file
	[ -f "$3" ] && echo "$2  $3" | sha256sum -c --quiet - 2>/dev/null && return 0
	curl -fsSL --retry 5 -o "$3" "$1"
	echo "$2  $3" | sha256sum -c -
}

cmd_post() {
	local asset=$1 T=$D/tmp t0=$SECONDS a
	[ -f "$D/stage/hax.jar" ] || { echo "no hax.jar: the atl stage did not run or was not restored"; exit 1; }
	# 1. StubGen on the host JDK (Oracle: openjdk 21), inputs = Oracle ~/atl2/sdk (same sha256)
	fetch "$SDK_URL" "$SDK_ZIP_SHA" "$T/platform-35.zip"
	fetch "$ASM_URL" "$ASM_SHA" "$T/asm.jar"
	fetch "$ASM_TREE_URL" "$ASM_TREE_SHA" "$T/asm-tree.jar"
	unzip -o -q -j "$T/platform-35.zip" android-35/android.jar -d "$T"
	echo "$ANDROID_JAR_SHA  $T/android.jar" | sha256sum -c -
	rm -rf "$T/stubgen" && mkdir -p "$T/stubgen"
	javac -nowarn -d "$T/stubgen" -cp "$T/asm.jar:$T/asm-tree.jar" "$H/stubgen/StubGen.java"
	(cd "$T/stubgen" && java -Xmx3g -cp "$T/asm.jar:$T/asm-tree.jar:." StubGen "$T/android.jar" "$D/stage/hax.jar" \
		"$D/stage/atl/lib/java/core-all_classes.jar" "$T/hax-full.jar" "$D/logs/stubgen-report.txt")
	# Temurin 8 aarch32 (client JIT) sometimes dies with SIGSEGV in dx on the N2 runner (run 41150087082); dx is
	# deterministic, so retry
	for a in 1 2 3; do
		dock bash /w/build/build-in-container.sh dx && break
		[ "$a" = 3 ] && { echo "dx failed 3 times"; exit 1; }
		log "dx attempt $a failed, retrying"
	done
	# 2. libatlbmpfix.so; it needs ART's libnativehelper headers (a sparse checkout if the art stage did not run)
	a=$D/src/art_standalone
	if [ ! -d "$a/libnativehelper/include/nativehelper" ]; then
		rm -rf "$a"
		git clone -q --filter=blob:none --no-checkout "$ATL_SOURCE/art_standalone.git" "$a"
		git -C "$a" checkout -q "$ART_REV" -- libnativehelper/include
	fi
	dock bash /w/build/build-in-container.sh bmpfix
	log "post32 done in $((SECONDS - t0)) s"
	# 3. VERSION (the order of Oracle's out/VERSION), bundle32.sh + bootimage32.sh (verbatim Oracle copies)
	{
		echo "vixl $VIXL_REV $VIXL_URL"
		echo "wolfssl $WOLFSSL_REV $WOLFSSL_URL"
		echo "libopensles-standalone $OPENSLES_REV $ATL_SOURCE/libopensles-standalone.git"
		echo "art_standalone $ART_REV $ATL_SOURCE/art_standalone.git"
		echo "bionic_translation $BIONIC_REV $ATL_SOURCE/bionic_translation.git"
		echo "android_translation_layer $ATL_REV $ATL_SOURCE/android_translation_layer.git"
	} > "$D/out/VERSION"
	t0=$SECONDS
	if [ "${DEBUG:-false}" = "true" ]; then
		log "debug variant: gdbserver + strace (+ ltrace) and DWARF .debug files (build/32/debug32.sh)"
		# one container: /w/AppDir32 lives in the container layer, so bundle + debug + boot image
		# must run in a single dock call (a second dock call starts from a fresh container)
		dock bash -c 'bash /w/build/oracle/bundle32.sh > /w/out/bundle32.log 2>&1 || { tail -30 /w/out/bundle32.log; exit 1; }
			tail -1 /w/out/bundle32.log; bash /w/build/debug32.sh || exit 1; bash /w/build/oracle/bootimage32.sh'
	else
		dock bash -c 'bash /w/build/oracle/bundle32.sh > /w/out/bundle32.log 2>&1 || { tail -30 /w/out/bundle32.log; exit 1; }
			tail -1 /w/out/bundle32.log; bash /w/build/oracle/bootimage32.sh'
	fi
	log "bundle + boot image + squashfs in $((SECONDS - t0)) s"
	mv "$D/out/runtime32.sqfs" "$D/out/$asset"
	(cd "$D/out" && sha256sum "$asset" > "$asset.sha256")
	cat "$D/out/$asset.sha256"
	ls -la "$D/out/$asset"
	{ echo "file=$D/out/$asset"; echo "sha256=$(cut -d' ' -f1 "$D/out/$asset.sha256")"; } >> "$OUT"
}

# compare <asset>: file list + sizes against Oracle's runtime32.sqfs listings (oracle/runtime32-*.lls: 81b6f128 =
# out/runtime32.sqfs of 2026-10-31 00:29, same patches as patches/oracle32; 5bc0bb01 = the image in twin2, before
# after/atl/0111), and the sha256 of every file against Oracle's AppDir32 (= 81b6f128). Report: $D/out/compare.txt
cmd_compare() {
	local a=$1 r=$D/out/compare.txt ref
	norm() { awk '{ p = $6; for (i = 7; i <= NF; i++) p = p " " $i; sub(/^squashfs-root\/?/, "", p);
		print $1, (substr($1, 1, 1) == "d" ? "-" : $3), p }' | LC_ALL=C sort -k3; }
	rm -rf "$D/tmp/x"
	dock sh -c "unsquashfs -lls -n /w/out/$a > /w/tmp/built.lls && unsquashfs -q -n -d /w/tmp/x /w/out/$a >/dev/null"
	(cd "$D/tmp/x" && find . -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum | sed 's#  \./#  #') > "$D/tmp/built.sha256"
	{
		echo "== $a vs Oracle runtime32.sqfs: entries $(grep -c . "$D/tmp/built.lls") here"
		for ref in 81b6f128 5bc0bb01; do
			norm < "$H/oracle/runtime32-$ref.lls" > "$D/tmp/o.lst"; norm < "$D/tmp/built.lls" > "$D/tmp/b.lst"
			echo "-- file list (mode, size, path) vs $ref ($(grep -c . "$D/tmp/o.lst") entries): $(diff "$D/tmp/o.lst" "$D/tmp/b.lst" | grep -c '^[<>]' || true) differing lines"
			diff "$D/tmp/o.lst" "$D/tmp/b.lst" | grep '^[<>]' | head -80 || true
		done
		LC_ALL=C join -j 2 -a1 -a2 -e MISSING -o 0,1.1,2.1 <(LC_ALL=C sort -k2 "$H/oracle/appdir32-81b6f128.sha256") \
			<(LC_ALL=C sort -k2 "$D/tmp/built.sha256") > "$D/tmp/j"
		echo "-- file contents vs Oracle AppDir32 (81b6f128): $(awk '$2 == $3' "$D/tmp/j" | wc -l) identical," \
			"$(awk '$2 != $3 && $2 != "MISSING" && $3 != "MISSING"' "$D/tmp/j" | wc -l) differ," \
			"$(awk '$3 == "MISSING"' "$D/tmp/j" | wc -l) only in Oracle, $(awk '$2 == "MISSING"' "$D/tmp/j" | wc -l) only here"
		awk '$2 != $3 { print "  " ($2 == "MISSING" ? "only here    " : $3 == "MISSING" ? "only Oracle  " : "differs      ") $1 }' "$D/tmp/j"
	} > "$r"
	cat "$r"
	rm -rf "$D/tmp/x"
}

case ${1:-} in
	env) cmd_env ;;
	compare) shift; cmd_compare "$@" ;;
	plan) shift; cmd_plan "$@" ;;
	comp) shift; cmd_comp "$@" ;;
	pack) shift; cmd_pack "$@" ;;
	post) shift; cmd_post "$@" ;;
	*) sed -n '2,8p' "$0"; exit 2 ;;
esac
