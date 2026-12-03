import os
p = os.environ.get("NR_APPRUN")
if not p:
    raise SystemExit("patchapprun.py: set NR_APPRUN to the AppRun to patch (build.sh does)")
s = open(p).read()
old = 'exec "$R/sys/lib/ld-linux.so.3"'
add = '''# no-root runtime: the boot image names its dex files under /tmp/atlnr/atl. The real files are in the app folder,
# and ART's default boot class path (from the real path) would not match the image. App compiles: dex2oat-nr.
BCP=
for j in core-oj apachehttp apache-xml bouncycastle core-junit core-libart hamcrest junit-runner okhttp wolfssljni; do
	BCP=$BCP${BCP:+:}$R/lib/java/dex/art/$j-hostdex.jar
done
# ATL_EXEC=<program>: run another program of the bundle (the no-root manager's GTK window) with this environment
if [ -n "${ATL_EXEC:-}" ]; then
	exec "$R/sys/lib/ld-linux.so.3" --library-path "$ATL32_LIBRARY_PATH" "$ATL_EXEC" "$@"
fi
'''
assert s.count(old) == 1 and "dex2oat-nr" not in s
s = s.replace(old, add + old)
o2_old = '"$R/bin/.elf/android-translation-layer" "$@"'
o2_new = '"$R/bin/.elf/android-translation-layer" -X -Xcompiler-option -X --no-generate-debug-info "$@"'
o2_repl = '"$R/bin/.elf/android-translation-layer" -X "-Xbootclasspath:$BCP" -X "-Xbootclasspath-locations:$BCP" \\\n\t-X "-Xcompiler:$R/bin/dex2oat-nr" -X -Xcompiler-option -X --no-generate-debug-info "$@"'
# Newer runtimes pass "-X -Xcompiler-option -X --no-generate-debug-info" between the program path and "$@",
# older ones don't. Both forms give the same result.
if s.count(o2_old) == 1 and s.count(o2_new) == 0:
    s = s.replace(o2_old, o2_repl)
elif s.count(o2_new) == 1 and s.count(o2_old) == 0:
    s = s.replace(o2_new, o2_repl)
else:
    raise AssertionError("no known android-translation-layer exec form (old=%d new=%d)" % (s.count(o2_old), s.count(o2_new)))
# ATL_GL=lg (LG's own GPU driver, PowerVR, in /usr/lib) in the jail. Two fixes, both found on a webOS 10 TV:
# - the link dir was /tmp/atlnr/lg-gl, inside the manager's /tmp/atlnr: an app (another user) cannot create it, so
#   no LG library was linked and the app had no EGL at all. Now one dir per user.
# - ATL's libGL.so.1 is glvnd and LG's libEGL is not a glvnd vendor, so every GL call that resolves to glvnd (the
#   app's GL imports, ATL's EGL glue) did nothing ("Failed to set up Skia Gr context", EGL_BAD_PARAMETER from
#   eglCreateImage). LG's libGLESv2 is preloaded: it comes first for every GL symbol. glvnd's libGL.so.1 stays for
#   libepoxy (it looks up glX functions in it).
o3 = 'G=/tmp/atlnr/lg-gl'
assert s.count(o3) == 1
s = s.replace(o3, 'G=/tmp/atlnr-lg-gl-$(id -u)')
o4 = '\texport __EGL_VENDOR_LIBRARY_DIRS=/nonexistent\n'
assert s.count(o4) == 1
s = s.replace(o4, o4 + '\texport LD_PRELOAD="$G/libGLESv2.so.2${LD_PRELOAD:+:$LD_PRELOAD}"\n')
# Use the TV's GPU by default: ATL_GL=lg (LG's PowerVR driver) and, under lg, GTK's ngl renderer.
# ATL_GL=sw still selects software GL where the runtime has Mesa.
g0 = '#   ATL_GL=sw (default)  mesa (llvmpipe/softpipe) for EGL/GLES; GTK draws with GSK_RENDERER (atld: cairo)'
assert s.count(g0) == 1
s = s.replace(g0, '#   ATL_GL=lg (default)  LG PowerVR libEGL/libGLESv2 from /usr/lib (the TV GPU); ATL_GL=sw selects mesa')
g1 = 'case "${ATL_GL:=sw}" in'
assert s.count(g1) == 1
s = s.replace(g1, 'case "${ATL_GL:=lg}" in')
g2 = '[ -n "${ATL_GSK:-}" ] && export GSK_RENDERER=$ATL_GSK'
assert s.count(g2) == 1
s = s.replace(g2, '[ "$ATL_GL" = lg ] && : "${ATL_GSK:=ngl}"\n' + g2)
# The TV's GL driver: names, a check in its own process, and what to do when it fails. Built on a PowerVR TV; other
# TVs (Mali) may name the libraries differently, have a driver that fails to load against this runtime's libraries,
# or only GLES 2 (Mali-400/450), which GTK's GPU renderer cannot use (it needs GLES 3.0).
o5 = """	for so in libEGL.so.1 libGLESv2.so.2 $ATL_LG_EXTRA; do
		for d in /usr/lib /lib; do
			[ -e "$d/$so" ] && { ln -sfn "$d/$so" "$G/$so"; break; }
		done
	done
"""
assert s.count(o5) == 1
s = s.replace(o5, "\tatl_lg_links \"$G\"\n")
g1n = 'case "${ATL_GL:=lg}" in'
assert s.count(g1n) == 1
probe = """# The TV's GL driver (ATL_GL=lg). atl_lg_links links it under the names ATL loads (libEGL.so.1, libGLESv2.so.2):
# the first of libEGL.so.1/libEGL.so and libGLESv2.so.2/libGLESv2.so in /usr/lib or /lib (Mali drivers often ship
# the short names), or ATL_LG_EGL / ATL_LG_GLES. bin/atlglprobe checks the driver in its own process, with this
# loader, library path and preload, once per boot and driver (cache: $G/probe.txt). It changes the start only when
# the result is clear:
#   no driver, or it does not load or crashes  ATL_GL=sw: the app starts without the TV's GL (GTK draws on the
#                                              CPU; an app that draws only with GL cannot start, as before)
#   GLES 2 only                                GTK draws on the CPU (its GPU renderer needs GLES 3.0); the app's
#                                              own GL still uses the driver
# Anything else (no display or context in the check, a timeout) is only logged: GTK falls back to the CPU itself.
#   ATL_GL_PROBE=0       skip the check        ATL_GL_PROBE_ONLY=1  print the result and exit (the manager reads it)
atl_gl_find() { for f in "$@"; do for d in /usr/lib /lib; do [ -e "$d/$f" ] && { echo "$d/$f"; return 0; }; done; done; return 1; }
atl_lg_links() { # dir
	mkdir -p "$1"
	e=${ATL_LG_EGL:-$(atl_gl_find libEGL.so.1 libEGL.so)}
	g=${ATL_LG_GLES:-$(atl_gl_find libGLESv2.so.2 libGLESv2.so)}
	rm -f "$1/libEGL.so.1" "$1/libGLESv2.so.2"
	[ -n "$e" ] && [ -e "$e" ] && ln -sfn "$e" "$1/libEGL.so.1"
	[ -n "$g" ] && [ -e "$g" ] && ln -sfn "$g" "$1/libGLESv2.so.2"
	for so in $ATL_LG_EXTRA; do
		for d in /usr/lib /lib; do
			[ -e "$d/$so" ] && { ln -sfn "$d/$so" "$1/$so"; break; }
		done
	done
}
if [ "${ATL_GL:-lg}" = lg ] && [ "${ATL_GL_PROBE:-1}" != 0 ] && [ -f "$R/bin/atlglprobe" ]; then
	ATL_GL=lg
	G=/tmp/atlnr-lg-gl-$(id -u)
	atl_lg_links "$G"
	P=$G/probe.txt
	K="$(cat /proc/sys/kernel/random/boot_id 2>/dev/null) $(ls -lL "$G"/*.so* "$R/bin/atlglprobe" 2>/dev/null | awk '{printf "%s:%s%s%s ", $9, $5, $6, $7 $8}')"
	if [ ! -e "$G/libEGL.so.1" ] || [ ! -e "$G/libGLESv2.so.2" ]; then
		printf 'key=%s\\nresult=no-driver\\negl=%s\\ngles=%s\\n' "$K" "$(readlink "$G/libEGL.so.1")" "$(readlink "$G/libGLESv2.so.2")" > "$P"
	elif [ "$(head -1 "$P" 2>/dev/null)" != "key=$K" ]; then
		# a driver that hangs while it loads never reaches the probe's own 6 s alarm: an outer timeout, if this
		# TV's timeout takes "timeout SECS PROG" (old busybox wants -t); the preload goes to the probe only
		TO=; timeout 5 true 2>/dev/null && TO="timeout 10"
		{ echo "key=$K"
		  ( unset WAYLAND_DISPLAY
		    PL="$G/libGLESv2.so.2${LD_PRELOAD:+:$LD_PRELOAD}"; unset LD_PRELOAD
		    export __EGL_VENDOR_LIBRARY_DIRS=/nonexistent
		    exec $TO "$R/sys/lib/ld-linux.so.3" --preload "$PL" --library-path "$G:$LP:/usr/lib:/lib" "$R/bin/atlglprobe" ) 2> "$G/probe.err"
		  echo "rc=$?"
		  tail -n 3 "$G/probe.err" | sed 's/^/stderr: /'; } > "$P.$$"
		mv -f "$P.$$" "$P"
	fi
	pv() { sed -n "s/^$1=//p" "$P" | tail -n 1; }
	ATL_GL_RESULT=$(pv result); PRC=$(pv rc)
	if [ "$ATL_GL_RESULT" = no-driver ] || { [ -n "$PRC" ] && [ "$PRC" != 0 ] && [ "$PRC" != 1 ] && [ "$PRC" != 3 ]; } \\
	   || { [ -z "$(pv egl_load)" ] && [ -n "$PRC" ]; }; then
		ATL_GL=sw
		W="not usable (${ATL_GL_RESULT:-load failed}${PRC:+, exit $PRC}): the app starts without it"
	elif [ "$ATL_GL_RESULT" = ok ]; then
		if [ "$(pv gles_major)" -ge 3 ] 2>/dev/null; then : "${ATL_GSK:=ngl}"; else : "${ATL_GSK:=cairo}"; fi
		W="ok"
	else
		W="${ATL_GL_RESULT:-no result} in the check: using it anyway"
	fi
	[ -n "$(pv gl_version)" ] && W="$W; $(pv gl_renderer), $(pv gl_version), $(pv platform) display"
	echo "AppRun: TV GL driver $(readlink "$G/libEGL.so.1" 2>/dev/null || echo none): $W -> ATL_GL=$ATL_GL${ATL_GSK:+ GSK=$ATL_GSK}" >&2
	if [ "${ATL_GL_PROBE_ONLY:-}" = 1 ]; then
		sed '/^key=/d' "$P"; echo "decision=ATL_GL=$ATL_GL${ATL_GSK:+ GSK=$ATL_GSK}"; exit 0
	fi
fi
[ "${ATL_GL_PROBE_ONLY:-}" = 1 ] && { echo "result=skipped"; echo "decision=ATL_GL=${ATL_GL:-lg}"; exit 0; }
"""
s = s.replace(g1n, probe + g1n)
# Per-app switches the runtime cannot detect by itself (apps whose main UI is a WebView, ...): the manager's
# app-env.conf, copied next to AppRun by build.sh. Early, so a line could also set the GL or GTK variables below.
a0 = 'A=$(cd "$(dirname "$self")" && pwd)\n'
assert s.count(a0) == 1
appenv = r'''# per-app switches from the manager (app-env.conf next to this file, see there): the line of the app's package
# (PKG= in the apk.conf next to the APK) exports its VAR=value words; a variable that is already set wins.
ATL_APK=
for a in "$@"; do case $a in *.apk) ATL_APK=$a ;; esac; done
if [ -n "$ATL_APK" ] && [ -f "$(dirname "$ATL_APK")/apk.conf" ]; then
	ATL_D=$(dirname "$ATL_APK")
	ATL_PKG=$(sed -n 's/^PKG=//p' "$ATL_D/apk.conf" | head -n 1)
	if [ -f "$A/app-env.conf" ]; then
		for kv in $(awk -v p="$ATL_PKG" '$1 == p { for (i = 2; i <= NF && $i !~ /^#/; i++) print $i; exit }' "$A/app-env.conf"); do
			k=${kv%%=*}
			case $k in "" | *[!A-Za-z0-9_]* | [0-9]*) continue ;; esac
			eval "[ -n \"\${$k+x}\" ]" && continue
			export "$kv"
			echo "AppRun: $ATL_PKG: $kv (the manager's app-env.conf)" >&2
		done
	fi
fi
'''
s = s.replace(a0, a0 + appenv)
open(p, "w").write(s)
print("ok")
