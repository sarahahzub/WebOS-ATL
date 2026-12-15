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
lp0 = 'LP=$G:$LP:/usr/lib:/lib'
assert s.count(lp0) == 1
s = s.replace(lp0, 'LP=${ATL_GL_WLDIR:+$ATL_GL_WLDIR:}$G:$LP:/usr/lib:/lib')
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
#   loads, but no display without a window     ATL_GL=sw and GDK_DISABLE=gl,vulkan,dmabuf (Mali: the GPU path ended
#   (Mali), or no config/context, a timeout    windows at once); a Wayland window check is recorded (wl_* lines)
#   ATL_GL_PROBE=0       skip the check        ATL_GL_PROBE_ONLY=1  print the result and exit (the manager reads it)
#   ATL_GL_PROBE_WINDOW=0  no Wayland window check (the manager: a test window closing while the manager's own window
#                          was up made webOS close the manager on Mali TVs; apps run the check before their window)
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
ATL_GL_ASKED=${ATL_GL:-}
# ATL_GPU_WL=0 (the launcher, run/gpu-off): this app ended within a minute on the GPU (e.g. LG C1, webOS 6.5.3:
# "Error flushing display: Invalid argument"), so it draws on the CPU, whatever the check says
if [ "${ATL_GPU_WL:-}" = 0 ] && [ "$ATL_GL_ASKED" != lg ]; then
	ATL_GL=sw
	export GDK_DISABLE=gl,vulkan,dmabuf
	echo "AppRun: GPU off for this app (it ended within a minute on the GPU; adding the app again clears it) -> ATL_GL=sw" >&2
fi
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
		export GDK_DISABLE=gl,vulkan,dmabuf
		W="not usable (${ATL_GL_RESULT:-load failed}${PRC:+, exit $PRC}): the app starts without it"
	elif [ "$ATL_GL_RESULT" = ok ] && [ "$(pv platform)" != default ]; then
		if [ "$(pv gles_major)" -ge 3 ] 2>/dev/null; then : "${ATL_GSK:=ngl}"; else : "${ATL_GSK:=cairo}"; fi
		W="ok"
	else
		# The driver loads but has no display without a window, or only its default (Wayland) one: Mali, LG's EGL 1.4
		# drivers (an LG C1, webOS 6.5.3, passed the old check on its default display, then every app ended at its
		# first GL flush with "Error flushing display: Invalid argument", issue #9). Once per boot and
		# driver, bin/atlglprobe checks the way apps draw (see atlglprobe.c): through a throwaway xdgshim (the bridge
		# apps use) to LG's compositor, wl_egl_window from the TV's own libraries, eglGetDisplay when the driver lists
		# no Wayland platform, a red pixel read back and one frame shown (wl_* lines in probe.txt).
		#   both work   ATL_GL=lg through that window path: the TV's libwayland-egl first ($G/wl), GTK on the GPU
		#               (ngl with GLES 3, else cairo). The launcher turns it off for an app that then ends within a
		#               minute (it passes ATL_GPU_WL=1, or 0 with run/gpu-off), as the Chromium launcher does after a
		#               GPU crash. Launchers without that fallback (apps added before 0.2.130) stay on the CPU.
		#   otherwise   ATL_GL=sw, GDK_DISABLE=gl,vulkan,dmabuf: GTK on the CPU (on a 2025 QNED the GPU path ended
		#               every window at once: "Error flushing display: Invalid argument"). Video stays on LG's decoder.
		# ENV_ATL_GL=lg in an app's apk.conf keeps the driver for that app either way.
		if [ "${ATL_GL_PROBE_WINDOW:-1}" != 0 ] && ! grep -q '^wl_rc=' "$P" 2>/dev/null; then
			mkdir -p "$G/wl"
			ln -sfn "$G/libEGL.so.1" "$G/wl/libEGL.so.1"; ln -sfn "$G/libGLESv2.so.2" "$G/wl/libGLESv2.so.2"
			TO=; timeout 5 true 2>/dev/null && TO="timeout 10"
			XS="$A/../bin/xdgshim"; TS=/tmp/xdg/wayland-glprobe-$(id -u); XP=
			if [ -x "$XS" ]; then
				rm -f "$TS"
				XDG_RUNTIME_DIR=/tmp/xdg XDGSHIM_DEBUG=1 XDGSHIM_APPID=atl.glprobe "$XS" "$TS" 2> "$G/probe-shim.err" &
				XP=$!
				i=0; while [ ! -S "$TS" ] && [ $i -lt 100 ]; do sleep 0.02; i=$((i+1)); done
				[ -S "$TS" ] || { kill $XP 2>/dev/null; XP=; }
			fi
			{ ( if [ -n "$XP" ]; then export WAYLAND_DISPLAY="$TS"; else unset WAYLAND_DISPLAY; fi
			    PL="$G/libGLESv2.so.2${LD_PRELOAD:+:$LD_PRELOAD}"; unset LD_PRELOAD
			    export __EGL_VENDOR_LIBRARY_DIRS=/nonexistent ATL_GL_PROBE_WAYLAND=1 XDG_RUNTIME_DIR=/tmp/xdg
			    exec $TO "$R/sys/lib/ld-linux.so.3" --preload "$PL" --library-path "$G/wl:$G:$LP:/usr/lib:/lib" "$R/bin/atlglprobe" ) 2> "$G/probe-wl.err" | grep '^wl_'
			  echo "wl_via=$([ -n "$XP" ] && echo xdgshim || echo compositor)"
			  tail -n 12 "$G/probe-wl.err" | sed 's/^/wl_stderr: /'; } >> "$P"
			[ -n "$XP" ] && { kill $XP 2>/dev/null; rm -f "$TS"; }
			# information for reports (the decision reads only the wl_ lines): the window bridge's own log of that
			# test, and the same test straight on LG's compositor (wld_ lines), as homebrew apps (Kodi, Moonlight,
			# SDL2 apps) draw: when only the bridge fails, the bug is in xdgshim
			[ -n "$XP" ] && tail -n 40 "$G/probe-shim.err" | sed 's/^/wl_shim: /' >> "$P"
			if [ -n "$XP" ] && [ -S /tmp/xdg/wayland-0 ]; then
				{ ( export WAYLAND_DISPLAY=wayland-0
				    PL="$G/libGLESv2.so.2${LD_PRELOAD:+:$LD_PRELOAD}"; unset LD_PRELOAD
				    export __EGL_VENDOR_LIBRARY_DIRS=/nonexistent ATL_GL_PROBE_WAYLAND=1 XDG_RUNTIME_DIR=/tmp/xdg
				    exec $TO "$R/sys/lib/ld-linux.so.3" --preload "$PL" --library-path "$G/wl:$G:$LP:/usr/lib:/lib" "$R/bin/atlglprobe" ) 2> "$G/probe-wld.err" | grep '^wl_' | grep -v -E '^wl_(globals|client_ext|egl_ext|iface)=' | sed 's/^wl_/wld_/'
				  tail -n 6 "$G/probe-wld.err" | sed 's/^/wld_stderr: /'; } >> "$P"
			fi
			WE=$(pv wl_egl_from)
			[ -n "$WE" ] && [ "$WE" != none ] && ln -sfn "$WE" "$G/wl/libwayland-egl.so.1"
		fi
		if [ "$ATL_GL_ASKED" = lg ]; then
			W="${ATL_GL_RESULT:-no result} in the check: the app asks for it (ATL_GL=lg)"
		elif [ "$(pv wl_result)" = ok ] && [ "$(pv wl_swap)" = ok ] && [ "${ATL_GPU_WL:-}" = 1 ]; then
			ATL_GL_WLDIR="$G/wl"
			if [ "$(pv wl_gles_major)" -ge 3 ] 2>/dev/null; then : "${ATL_GSK:=ngl}"; else : "${ATL_GSK:=cairo}"; fi
			W="GPU through the Wayland window ($(pv wl_gl_renderer), $(pv wl_gl_version), $(pv wl_display) display, wl_egl from $(pv wl_egl_from))"
		else
			ATL_GL=sw
			export GDK_DISABLE=gl,vulkan,dmabuf
			CHK="${ATL_GL_RESULT:-no result} in the check"; [ "$ATL_GL_RESULT" = ok ] && CHK="only a default display in the check"
			W="$CHK, Wayland window check: $(pv wl_result)$(case "${ATL_GPU_WL:-}" in 0) echo ", GPU off for this app after a crash";; 1) ;; *) echo ", launcher without the GPU fallback (add the app again)";; esac): GTK draws on the CPU"
		fi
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
