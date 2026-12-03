#!/bin/bash
# debug32.sh: DEBUG-ONLY post-bundle step for the atl32 debug image variant (atl-build32.yml debug=true).
# Runs INSIDE the atl32-env container (debian trixie armel, `setarch linux32`) after oracle/bundle32.sh and
# before oracle/bootimage32.sh, so everything it adds lands in the squashfs. Normal builds never run this
# (ci.sh gates on DEBUG=true); the env image, component caches and the normal image are untouched.
# Adds to the AppDir (/w/AppDir32):
#   atl/bin/{gdbserver,strace,ltrace}   Debian armel binaries, wrapped like bundle32's program wrappers
#                                        (real ELF in atl/bin/.elf/, sh wrapper through the bundled loader)
#   atl/sys/lib/<deps>                 ldd closure of the three tools (only libs not already in the image)
#   <lib>.debug next to each ATL/ART lib
#                                        DWARF extracted from the UNstripped prefix libs (bundle32 strips only
#                                        the AppDir copies), with .gnu_debuglink added so gdb finds them
#   VERSION gains a "debug ..." line.
set -euo pipefail
A=${1:-/w/AppDir32}
P=/tmp/atl32/atl
S=$A/atl/sys
log() { echo "[debug32 $(date -u +%T)] $*"; }
export DEBIAN_FRONTEND=noninteractive LC_ALL=C.UTF-8

[ -d "$A/atl" ] || { echo "debug32: $A/atl missing (bundle32.sh must run in the same container)" >&2; exit 1; }
log "AppDir before: $(du -sh "$A" | cut -f1)"
# 1. debug tools from the pinned Debian snapshot (same sources as env.sh)
apt-get update -qq
apt-get install -y --no-install-recommends gdbserver strace || { echo "debug32: gdbserver/strace install failed" >&2; exit 1; }
apt-get install -y --no-install-recommends ltrace || log "WARNING: ltrace not installable, continuing without it"
apt-get clean

# libs already in the image (atl/lib + atl/lib/art + sys/lib), for the closure below
declare -A have
while IFS= read -r f; do have[$(basename "$f")]=1; done < <(find "$A/atl" \( -type f -o -type l \) -name '*.so*')

wrap() { # <name>: sh wrapper in atl/bin/<name> for the ELF in atl/bin/.elf/<name> (same shape as bundle32.sh wrap)
	local n=$1
	cat > "$A/atl/bin/$n" <<EOF
#!/bin/sh
# runtime32 debug tool: start .elf/$n with the image's loader and libraries (see AppRun)
R=/tmp/atl32/atl
exec "\$R/sys/lib/ld-linux.so.3" --library-path "\${ATL32_LIBRARY_PATH:-\$R/lib:\$R/lib/art:\$R/lib/java/dex/art/natives:\$R/sys/lib:\$R/sys/lib/pulseaudio}" --argv0 "\$0" "\$R/bin/.elf/$n" "\$@"
EOF
	chmod 755 "$A/atl/bin/$n"
}

tools=""
for t in gdbserver strace ltrace; do
	[ -x "/usr/bin/$t" ] || { log "no /usr/bin/$t, skipping"; continue; }
	mkdir -p "$A/atl/bin/.elf"
	cp -L "/usr/bin/$t" "$A/atl/bin/.elf/$t"
	wrap "$t"
	# ldd closure: copy what the tool needs and the image does not have yet
	while read -r name path; do
		[ -n "$path" ] && [ -f "$path" ] || continue
		[ -n "${have[$name]:-}" ] && continue
		cp -L "$path" "$S/lib/$name"
		have[$name]=1
		log "tool dep: +$name"
	done < <(LD_LIBRARY_PATH="$P/lib:$P/lib/art:$S/lib" ldd "/usr/bin/$t" 2>/dev/null | awk '$2 == "=>" && $3 ~ /^\// { print $1, $3 }')
	tools="$tools $t"
done
[ -n "$tools" ] || { echo "debug32: no debug tools installed" >&2; exit 1; }
log "tools:$tools"

# 2. DWARF .debug files for the ATL/ART prefix libs (unstripped in the prefix; AppDir copies were stripped
#    --strip-debug by bundle32.sh, symbol tables kept). .debug sits next to its lib; .gnu_debuglink names it.
find "$P/bin" "$P/lib" -type f | while IFS= read -r f; do
	file -b "$f" | grep -q '^ELF 32-bit.*with debug_info' || continue
	rel=${f#$P/}
	# AppDir counterpart: bin programs were wrapped into bin/.elf/ by bundle32.sh,
	# so atl/bin/<name> is a sh wrapper, not the ELF -- objcopy on it fails with
	# "file format not recognized" (run 43384049434, dex2oat). Resolve to the real ELF.
	target="$A/atl/$rel"
	if ! file -b "$target" 2>/dev/null | grep -q '^ELF 32-bit'; then
		elf="$A/atl/bin/.elf/$(basename "$f")"
		if [ -f "$elf" ] && file -b "$elf" | grep -q '^ELF 32-bit'; then target="$elf";
		else log "WARNING: no ELF counterpart for $rel, skipping .debug"; continue; fi
	fi
	# one odd file must never fail the whole debug build again
	objcopy --only-keep-debug "$f" "$target.debug" || { log "WARNING: only-keep-debug failed for $rel, skipping"; continue; }
	# --add-gnu-debuglink resolves the .debug file relative to the CWD (it reads it
	# for the CRC), so run it from the target's directory with bare names -- the
	# stored link is then just "<name>.debug", which gdb finds next to the lib
	# (run 43388479298: basename from elsewhere -> "cannot fill debug link
	# section ... No such file or directory" for all 25 files, .debug files: 0).
	(cd "$(dirname "$target")" && objcopy --add-gnu-debuglink="$(basename "$target").debug" "$(basename "$target")") || { log "WARNING: add-gnu-debuglink failed for $rel, skipping"; rm -f "$target.debug"; continue; }
	chmod 644 "$target.debug"
done
n=$(find "$A/atl" -name '*.debug' | wc -l)
log ".debug files: $n, $(du -sh "$A/atl" | cut -f1) in atl/"

echo "debug variant: tools:$tools + DWARF .debug for ATL/ART libs (debug-only, not the default image)" >> "$A/VERSION"
log "AppDir after: $(du -sh "$A" | cut -f1)"
