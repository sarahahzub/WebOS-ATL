#!/bin/sh
# bin/run.sh of a ATL WebOS no-root app (made by the manager io.github.sarahahzub.webosatl): starts the manager's shared ATL runtime
# with this app's APK. Data and logs are in this app's run/ folder. bin/run is atlvdec (the hardware video helper):
# started by SAM it execs this script; started here with a socket path it is the helper. LG's media pipeline only
# accepts (and shows the picture of) a player whose exe is the app's bin/run, the exe of the app's luna role.
[ "${1:-}" = --rootd ] && exit 2  # a bin/run without the root helper (below) ends here, as root: not another start
D=$(cd "$(dirname "$0")/.." && pwd)
ID=$(basename "$D")
M=$(dirname "$D")/@MANAGER@
R=$D/run
ulimit -c 0
umask 022  # manager reads the launcher logs
# the state of an app that was removed from this folder (nrmgr.py, _run_afresh)
for f in "$D"/run.old-*; do [ -d "$f" ] && rm -rf "$f" 2>/dev/null < /dev/null & done
# a toast names the problem on the TV (best effort: luna-send may be absent in the jail); the log line stays either way
toast() { for b in luna-send-pub luna-send; do command -v $b >/dev/null 2>&1 && $b -n 1 luna://com.webos.notification/createToast "{\"sourceId\":\"$ID\",\"message\":\"$1\"}" >/dev/null 2>&1 && return 0; done; return 0; }
title() { T=$(sed -n 's/.*"title"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$D/appinfo.json" 2>/dev/null | head -1); [ -n "$T" ] || T="$ID"; printf '%s' "$T" | tr -d '"\'; }
@PRIVATE_STATE@
# problem reports (manager page "Get report", report.py): the last 3 runs' logs are kept (<log>, .run1, .run2) and
# run/runs.log records each start and how it ended
rot() {
	[ -f "$1.run1" ] && mv -f "$1.run1" "$1.run2"
	if [ ! -f "$1" ]; then rm -f "$1.run1"; return; fi
	cat "$1.1" "$1" > "$1.t" 2>/dev/null; rm -f "$1" "$1.1"
	if [ "$(wc -c < "$1.t")" -gt 1048576 ]; then  # like report.rotate: the first 256 KB and the last 768 KB
		{ dd if="$1.t" bs=262144 count=1 2>/dev/null; printf '\n[... ATL WebOS: the middle of this run left out ...]\n'; tail -c 786432 "$1.t"; } > "$1.run1"
		rm -f "$1.t"
	else
		mv -f "$1.t" "$1.run1"
	fi
}
for f in nr app shim vdec; do [ -f "$R/$f.log.prev" ] && [ ! -f "$R/$f.log.run1" ] && mv -f "$R/$f.log.prev" "$R/$f.log.run1"; rot "$R/$f.log"; done
# the TV web engine helper's logs (run/cbe) get every run appended (each starts with a "---- helper start" line):
# their last 256 KB stay, rewritten in place (the engine appends to cbe.log while it runs)
cbetrim() { for f in "$R/cbe/cbe.log" "$R/cbe/atlcbe.log"; do
	[ -f "$f" ] && [ "$(wc -c < "$f")" -gt 262144 ] && tail -c 262144 "$f" > "$f.t" && cat "$f.t" > "$f"
	rm -f "$f.t"
done; }
# Some TVs do not let the manager write into this app's folder. What its page sets then waits in the manager's own
# folder and is taken over here; the folder is opened for the next time where it is this app's to open.
W=$M/run/apps/$ID
if [ -d "$W" ]; then
	[ -O "$R" ] && chmod 777 "$R" 2>/dev/null
	[ -f "$W/settings.conf" ] && cp "$W/settings.conf" "$R/settings.conf.new" && mv -f "$R/settings.conf.new" "$R/settings.conf"
	[ -f "$W/extra-logging-on" ] && touch "$R/extra-logging-on" 2>/dev/null
	[ -f "$W/extra-logging-off" ] && rm -f "$R/extra-logging-on" "$R/extra-logging-next"
	[ -f "$W/gpu-again" ] && rm -f "$W/gpu-again" 2>/dev/null && rm -f "$R/gpu-off" "$R/gpu-failed"
fi
up() { cut -d' ' -f1 /proc/uptime; }
rec() { [ -f "$R/runs.log" ] && tail -n 29 "$R/runs.log" > "$R/runs.log.tmp" && mv -f "$R/runs.log.tmp" "$R/runs.log"; echo "$1" >> "$R/runs.log"; }
# extra logging (the page's switch: extra-logging-on stays until it is turned off; extra-logging-next is an older
# page's request for one start): debug logs only, no behaviour change; logs may grow 4x before they are trimmed
LIM=524288; XENV=; XL=false
if [ -f "$R/extra-logging-on" ] || [ -f "$R/extra-logging-next" ]; then
	rm -f "$R/extra-logging-next"; : > "$R/extra-logging"; LIM=2097152; XL=true
	XENV="XDGSHIM_DEBUG=1 ATL_KEY_TRACE=4000 ATL_DPAD_DEBUG=1 ATL_SKIA_ROOT_STATS=1 ATL_TOUCH_DEBUG=1 ATL_HWDEC_DEBUG=1 ATLVDEC_SF_DEBUG=1 ATL_SWAPDIAG=1 ATLCBE_DEBUG=1"
else
	rm -f "$R/extra-logging"
fi
L=$R/nr.log
o() { echo "$(up) $*" >> "$L"; }
o "start $ID uid $(id -u) $(awk '/MemAvailable/{printf "avail=%dMB", $2/1024}' /proc/meminfo)${XENV:+ extra logging}"
rec "{\"ev\": \"start\", \"t\": $(date +%s), \"up\": $(up), \"extra\": $XL}"
# not started: the toast, and the end of this run in runs.log (without it the manager takes the app for running)
refuse() { toast "ATL WebOS: $1"; rec "{\"ev\": \"end\", \"t\": $(date +%s), \"up\": $(up), \"how\": \"not started: $1\"}"; exit 1; }
if [ ! -x "$M/rt/AppRun" ]; then
	o "the ATL WebOS manager (@MANAGER@) with the runtime is not installed"
	refuse "$(title) needs the manager — reinstall ATL WebOS to use it"
fi
# the shared runtime link is a singleton in sticky /tmp: a removed manager can leave it dangling at a deleted rt,
# and this app's user cannot unlink another user's link. AppRun would fail on a missing ld-linux; say so instead.
if [ -L /tmp/atlnr/atl ] && [ ! -e /tmp/atlnr/atl ]; then
	rm -f /tmp/atlnr/atl 2>/dev/null
	if [ -L /tmp/atlnr/atl ]; then
		o "/tmp/atlnr/atl is dangling (a removed manager's runtime link) and cannot be replaced — restart the TV"
		refuse "$(title) cannot start — restart the TV, then open ATL WebOS"
	fi
fi
# USB storage (rules 2 and 3): app.apk and the ART cache may live on a USB stick, as symlinks to it.
# The drive must be mounted before the app starts — a drive plugged in while the TV booted may be
# listed but not mounted. Refuse with a toast instead of letting ATL fail with "file doesn't seem
# to exist".
if [ -L "$D/app.apk" ] && [ ! -e "$D/app.apk" ]; then
	o "app.apk is a dangling symlink (the USB drive is not mounted)"
	refuse "$(title) is on a USB drive — plug the USB drive in again"
fi
# Rule 2 safety net: ART writing straight onto USB makes 0-byte cache files. If the USB cache holds
# any, the cache is unusable — refuse so the manager page can offer the move back to internal.
if [ -L "$R/home/.cache/art/arm" ]; then
	ZERO=$(find -L "$R/home/.cache/art/arm" -type f -size 0c 2>/dev/null | head -1)
	if [ -n "$ZERO" ]; then
		o "USB ART cache holds 0-byte files ($ZERO) — refusing to start; move the app back to internal storage"
		refuse "$(title) needs moving back to internal storage — open ATL WebOS"
	fi
fi
# install-time preparation: the manager compiled this app's code at install (run/home/.cache/art/arm/.atl-prep names
# the runtime). After a manager update those files belong to another runtime: drop them, ART compiles again now.
C=$R/home/.cache/art/arm
if [ -f "$C/.atl-prep" ]; then
	B=$M/rt/atl/lib/java/dex/art/oat/arm
	# stat, not wc -c: busybox wc reads the whole file (boot.oat is 19 MB), 0.39 s of every start on a 1.2 GB TV
	NOW="$(cat "$M/rt/IMAGE" 2>/dev/null) $(stat -c %s "$B/boot.art" 2>/dev/null) $(stat -c %s "$B/boot.oat" 2>/dev/null)"
	if [ "$(cat "$C/.atl-prep" 2>/dev/null)" != "$NOW" ]; then
		o "prepared ART cache is for another runtime: removed, ART compiles again"
		rm -f "$C"/* "$C/.atl-prep" 2>/dev/null
	fi
fi
# the install also unpacked the native libraries (run/private/data/app.apk_/.atl-libs, before the move into
# run/private: run/data/app.apk_/.atl-libs; app.apk's size and mtime, the number of libraries). While app.apk is that file and the libraries are there, ATL skips its walk through the APK.
SKIPLIB=
LB=$P/data/app.apk_
if [ -f "$LB/.atl-libs" ] && [ ! -L "$D/app.apk" ]; then
	read -r LS LT LN < "$LB/.atl-libs"
	HAVE=$(ls "$LB/lib" 2>/dev/null | grep -v '\.atl-tmp$' | wc -l)
	if [ "$LS $LT" = "$(stat -c '%s %Y' "$D/app.apk" 2>/dev/null)" ] && [ "${LN:-x}" -le "$HAVE" ] 2>/dev/null; then
		SKIPLIB=1
		o "native libraries: unpacked at install ($LN), ATL does not look through the APK"
	else
		o "native libraries: the install's list does not match (app.apk or lib/ changed); ATL looks through the APK"
	fi
fi
# room to start: ATL writes caches, logs and app data from its first second; a full flash fails the start half way
FREE=$(df -k "$R" 2>/dev/null | awk 'NR==2 {print int($4/1024)}')
if [ -n "$FREE" ] && [ "$FREE" -lt 8 ]; then
	o "only $FREE MB free on the app storage: not starting"
	refuse "not enough free space to start $(title) ($FREE MB free) - remove an app in ATL WebOS"
fi
# settings: run/settings.conf (written by the manager's page) over the defaults in apk.conf
cv() { v=$(sed -n "s/^$1=//p" "$R/settings.conf" 2>/dev/null | head -1); [ -n "$v" ] || v=$(sed -n "s/^$1=//p" "$D/apk.conf" 2>/dev/null | head -1); echo "$v"; }
DP=$(cv DPAD); [ -n "$DP" ] || DP=keys; [ "$DP" = mouse ] && DP=
SC=$(cv SOFTCURSOR)
HW=$(cv HWDEC)
# An app's views draw through Skia (libatlskia.so) on the GPU unless its settings say otherwise: SKIA=0 for GTK's own
# drawing. SKIA=1 (Skia on the CPU, from before the two Skia choices were merged) draws as the default now. GTK's
# renderer asks the driver for a fresh full-screen texture about every frame while an app redraws (a 1.2 GB TV,
# scrolling a React Native app: 88.4 MB/s of GPU memory, and the app closed for low memory within 16-25 s); Skia
# draws a window whole into one surface it reuses (5.4 MB/s on the same path, and it ran for over six minutes).
# On a TV whose GTK does not render with GL, ATL_SKIA_GPU falls back to Skia on the CPU.
SKIAENV="ATL_SKIA=1 ATL_SKIA_GPU=1"
if [ "$(cv SKIA)" = 0 ]; then SKIAENV=; fi
mkdir -p /tmp/xdg 2>/dev/null
S=/tmp/xdg/wayland-$(echo "$ID" | tr . -)
rm -f "$S"  # the last run's: it stays, and the wait below would take it for the new bridge's (app without a display)
# hardware video (HWDEC=0 in the app's settings: software decoding): atlvdec = this app's bin/run, socket V; the
# window is exported (XDGSHIM_EXPORT) so the helper can place the video plane under it and xdgshim cuts the hole
V=/tmp/xdg/atlvdec-$(echo "$ID" | tr . -)
# a rooted TV: Homebrew Channel starts bin/run as this app's root helper (native/atlvdec/rootd.c: game controllers, USB
# devices if the app's settings allow them, CPU speed). Everything started below inherits its priority, so it is waited
# for, 2 s at most. Homebrew Channel leaves /tmp/webosbrew_startup when it starts as root at boot: a TV without it skips this. ATL_ROOTD is set after an exec of this script: still there
if [ -z "${ATL_ROOTD:-}" ] && [ -f /tmp/webosbrew_startup ]; then
	export ATL_ROOTD=$V.root
	rm -f "$ATL_ROOTD"
	HB="{\"command\":\"'$D/bin/run' --rootd '$ATL_ROOTD' $(id -u) $$ $([ "$(cv ENV_ATL_USB)" = 1 ] && echo 1 || echo 0) >/dev/null 2>&1 &\"}"
	( for b in luna-send-pub luna-send; do
		command -v $b >/dev/null 2>&1 || continue
		$b -n 1 luna://org.webosbrew.hbchannel.service/exec "$HB" 2>&1 | head -c 300 &
		p=$!; i=0; n=6  # 5 s at most; 0.3 s after its answer the other one is tried
		while [ ! -S "$ATL_ROOTD" ] && [ $i -lt 100 ] && [ $n -gt 0 ]; do sleep 0.05; kill -0 $p 2>/dev/null || n=$((n-1)); i=$((i+1)); done
		kill $p 2>/dev/null
		[ -S "$ATL_ROOTD" ] && break
	done ) < /dev/null >> "$L" 2>&1 &
	i=0; while [ ! -S "$ATL_ROOTD" ] && [ $i -lt 40 ]; do sleep 0.05; i=$((i+1)); done
	o "root helper: $([ -S "$ATL_ROOTD" ] && echo running || echo "none after 2 s (Homebrew Channel did not start it)")"
fi
VDEC=
if [ "$HW" != 0 ] && [ -x "$D/bin/run" ] && [ -f "$D/bin/run.sh" ] && [ "$(head -c 4 "$D/bin/run")" = "$(printf '\177ELF')" ]; then
	rm -f "$V.winid" "$V.winid.region"
	# what the TV's decoder takes (codecs, sizes, HDR/Dolby Vision/DTS flags): the helper writes it at every start,
	# keeping the TV's flags from the last start on the same firmware; ATL advertises from it (AtlHwCaps)
	env $XENV APPID=$ID SDL_WEBOS_ACCESS_POLICY_KEYS_BACK=true ATLVDEC_SDL=1 ATLVDEC_WINID_FILE="$V.winid" ATLVDEC_CAPS="$R/hwcaps.json" \
		"$D/bin/run" "$V" 2>> "$R/vdec.log" &
	VDEC=$!
	o "hardware video helper pid $VDEC"
	HWENV="ATL_AWAKE=$V.awake ATL_HWDEC=1 ATL_HWDEC_SOCK=$V ATL_HWDEC_CAPS=$R/hwcaps.json"
	SHENV="XDGSHIM_EXPORT=$V.winid XDGSHIM_NOOPAQUE=1"
	if grep -q '^video-hole=clear' "$M/rt/atl/FEATURES" 2>/dev/null; then SHENV="$SHENV XDGSHIM_HOLE=clear"; fi
else
	HWENV=; SHENV=
	o "hardware video off"
	if [ "$(head -c 4 "$D/bin/run" 2>/dev/null)" = "$(printf '\177ELF')" ]; then  # still the screen saver guard
		env APPID=$ID ATLVDEC_GUARD_ONLY=1 "$D/bin/run" "$V" 2>> "$R/vdec.log" &
		VDEC=$!
		HWENV="ATL_AWAKE=$V.awake"
	fi
fi
# WebViews on the TV's own web engine (LG's libcbe.so, the Chromium webOS runs its web apps on): the app's bin/run
# with libatlcbe.so next to it is the engine helper, started by ATL at the first WebView (android.webkit.CbeEngine);
# its window joins the surface group xdgshim makes this window own. Every WebView of every app uses it.
CBEENV=
cbetrim
if [ -f /usr/lib/libcbe.so ] && [ -f "$D/bin/libatlcbe.so" ] && \
   [ "$(head -c 4 "$D/bin/run")" = "$(printf '\177ELF')" ]; then
	mkdir -p "$R/cbe" || exit 1
	if [ ! -d "$R/cbe/user-data" ]; then
		(umask 077; mkdir "$R/cbe/user-data") || exit 1
	fi
	CBEENV="ATL_WEBVIEW_ENGINE=lg ATL_CBE_EXE=$D/bin/run ATL_CBE_DATA=$R/cbe ATL_CBE_GROUP=$ID ATL_CBE_LDPATH=/mnt/bsppart/bsp/lib:/mnt/bsppart/bsp/usr/lib:/mnt/license/usr/lib"
	# the engine shows its window only once this ATL window is on screen (xdgshim writes the file then)
	CBEENV="$CBEENV ATLCBE_SHOWN=$R/cbe/owner.shown"
	SHENV="$SHENV XDGSHIM_GROUP=$ID XDGSHIM_SHOWN=$R/cbe/owner.shown"
	o "WebView engine: the TV's (LG)"
fi
# extractNativeLibs="false" (apk.conf LIBS_IN_APK=lib/<abi>/): Android loads the libraries from the APK and dladdr
# names them "<apk>!/lib/<abi>/<name>"; bionic's dladdr does the same for the unpacked ones (runtime 0.2.141+)
LIBENV=
LA=$(sed -n 's/^LIBS_IN_APK=//p' "$D/apk.conf" 2>/dev/null | head -1)
[ -n "$LA" ] && LIBENV="ATL_NATIVE_LIB_DIR=$P/data/app.apk_/lib ATL_NATIVE_LIB_APK=$D/app.apk!/$LA"
# the start splash (runtime compat17+, ATL zzz93533): LG's launch picture stays in the window until the app has
# drawn its content (LG removes its own at the window's first frame, often seconds before the app draws)
SPENV=
[ -f "$D/splash.png" ] && SPENV="ATL_START_SPLASH=$D/splash.png"
# XDGSHIM_TI: run/ti.in takes phone typing and test keys ("k <evdev code> <1|0>": no LG input, the screen can stay off)
env $XENV XDG_RUNTIME_DIR=/tmp/xdg XDGSHIM_APPID=$ID XDGSHIM_TI="$R/ti" $SHENV ${DP:+XDGSHIM_DPAD=$DP} ${SC:+XDGSHIM_SOFTCURSOR=$SC} "$M/bin/xdgshim" -1 "$S" 2>> "$R/shim.log" &
SHIM=$!
# the bridge makes its socket at once, but on a TV short of memory (apps in swap) its start can take more than the
# 4 s this waited (the manager failed that way), and the app then started without a display: up to 20 s while it runs
i=0; while [ ! -S "$S" ] && [ $i -lt 1000 ] && kill -0 $SHIM 2>/dev/null; do sleep 0.02; i=$((i+1)); done
o "wayland socket $( [ -S "$S" ] && echo ok || echo missing) after $i polls"
# the manager's General settings (run/general.conf) first: the app's own ENV_ lines, later, win
EXTRA=$( (sed -n 's/^ENV_//p' "$M/run/general.conf" 2>/dev/null; sed -n 's/^ENV_//p' "$D/apk.conf"; sed -n 's/^ENV_//p' "$R/settings.conf" 2>/dev/null) | tr '\n' ' ')
# atlfix32.so is optional. If the TV's loader can't load a preload (e.g. a symbol version is missing),
# the process dies at exec, so test it with /bin/true first and leave it out if it fails.
PRELOAD=
if [ -f "$M/bin/atlfix32.so" ] && LD_PRELOAD="$M/bin/atlfix32.so" /bin/true 2>/dev/null; then
	PRELOAD="$M/bin/atlfix32.so"
else
	o "atlfix32.so does not load under this TV's loader; starting without the preload (LG PulseAudio fix + crash backtrace off)"
fi
# sound goes to the TV's PulseAudio; without its socket ALSA's default falls back to a hardware device that takes the
# audio without playing it (no sound, an underrun at every write). Where the socket is differs between webOS versions.
PS=
for ps_s in /var/run/pulse/native /run/pulse/native /tmp/pulse/native /var/run/pulse-system/native /tmp/pulseaudio/native \
	/var/run/user/*/pulse/native /run/user/*/pulse/native; do
	[ -S "$ps_s" ] && { PS=$ps_s; break; }
done
# LG webOS 3.9 (PulseAudio 2.1 / protocol 26) rejects the extra boolean
# atlfix adds for LG PulseAudio 15. Query the actual running server, with a
# bounded timeout; leave unknown/newer servers and explicit settings alone.
PAENV=
if [ -n "$PS" ]; then
	o "sound: PulseAudio at $PS"
	case " $EXTRA " in
		*" ATLFIX_NOPA="*) ;;
		*)
			if command -v pactl >/dev/null 2>&1 && command -v timeout >/dev/null 2>&1; then
				painfo=$(LC_ALL=C PULSE_SERVER="unix:$PS" timeout 2 pactl info 2>/dev/null) ||
					painfo=$(LC_ALL=C PULSE_SERVER="unix:$PS" timeout -t 2 pactl info 2>/dev/null) || painfo=
				if printf '%s\n' "$painfo" | grep -Eq '^Server Protocol Version:[[:space:]]*26$' &&
				   printf '%s\n' "$painfo" | grep -Eq '^Server Version:[[:space:]]*2[.]1($|[.-])'; then
					PAENV=ATLFIX_NOPA=1
					o "sound: legacy PulseAudio 2.1/protocol 26; skipping newer-server extra boolean"
				fi
				unset painfo
			fi ;;
	esac
else
	o "sound: no PulseAudio socket found ($(ls -d /var/run/pulse* /run/pulse* /tmp/pulse* /var/run/user/*/pulse* 2>/dev/null | tr '\n' ' ')); ALSA plays on the hardware device"
	PS=/var/run/pulse/native
fi
# the GPU through the Wayland window (Mali TVs, see AppRun): off for this app after it ended within a minute on it
GPUENV=ATL_GPU_WL=1
# run/gpu-off holds the versions of ATL WebOS and the TV's software it was written with: another version of either
# may have fixed it, so the app gets one more try. ATL_GPU_SKIP: only this start, right after a failure
GPUVER=$(sed -n 's/.*"version"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$M/appinfo.json" 2>/dev/null; cat /etc/os-release /proc/version 2>/dev/null)
if [ -f "$R/gpu-off" ] && [ "$(cat "$R/gpu-off")" != "$GPUVER" ]; then
	mv -f "$R/gpu-off" "$R/gpu-failed"
	o "GPU off since another version of ATL WebOS or the TV's software: trying it again"
fi
if [ -f "$R/gpu-off" ] || [ -n "${ATL_GPU_SKIP:-}" ]; then GPUENV=ATL_GPU_WL=0; fi
# ATL accepts multiple APKs. Keep app.apk first for data and native libraries.
RESAPK=
if grep -qx 'DENSITY_SPLIT=1' "$D/apk.conf"; then
    RESAPK="$D/density.apk"
fi
# Match xdgshim's initial TV surface before the first layout. Leanback apps
# such as Anilife can position startup dialogs before GTK's first resize.
TVSIZE=
if grep -qx 'LEANBACK=1' "$D/apk.conf"; then
    export ATL_LEANBACK=1 ATL_FORCE_FULLSCREEN=1 ATL_DISABLE_WINDOW_DECORATIONS=1
    TVSIZE="-w 1920 -h 1080"
fi
GT0=$(up)
env $XENV XDG_RUNTIME_DIR=/tmp/xdg WAYLAND_DISPLAY="$S" HOME="$P/home" ANDROID_APP_DATA_DIR="$P/data" $GPUENV \
	GSK_RENDERER=cairo PULSE_SERVER=unix:$PS $PAENV \
	SHARUN_ALLOW_LD_PRELOAD=1 LD_PRELOAD="$PRELOAD" \
	ATL_INPUT_FIFO="$R/ti.in" ATL_IS_TELEVISION=1 ATL_DENSITY=320 WEBOSATL_RUNTIME="$M/rt" ${SKIPLIB:+ATL_SKIP_NATIVES_EXTRACTION=1} \
	GIO_EXTRA_MODULES= $HWENV $SKIAENV $CBEENV $SPENV $LIBENV $EXTRA \
	sh "$M/rt/AppRun" $TVSIZE "$D/app.apk" ${RESAPK:+"$RESAPK"} >> "$R/app.log" 2>&1 &
ATL=$!
o "ATL pid $ATL (kernel $(uname -r))"
# extra logging: where the app stands 20 s after its start (AppRun execs the loader, so $ATL is the app). An app that
# never writes to app.log and never shows a window (webOS 3.9, issue 19) is then caught in the act: its state, the
# kernel call each thread waits in (first number of syscall), sandbox flags, and what app.log holds by then.
if [ "$XL" = true ]; then
	( sleep 20
	  kill -0 $ATL 2>/dev/null || exit 0
	  {
		echo "$(up) app at 20 s: app.log $(wc -c < "$R/app.log" 2>/dev/null) bytes"
		grep -E '^(Name|State|Threads|VmRSS|Seccomp|NoNewPrivs|CapEff):' /proc/$ATL/status 2>&1 | tr '\n\t' '  '; echo
		for t in /proc/$ATL/task/*; do
			echo "  thread ${t##*/} $(cat $t/comm 2>/dev/null) wchan=$(cat $t/wchan 2>/dev/null) syscall=$(cut -d' ' -f1 $t/syscall 2>/dev/null)"
		done | head -40
		echo "  exe $(readlink /proc/$ATL/exe 2>/dev/null); maps: $(grep -c . /proc/$ATL/maps 2>/dev/null) lines, $(grep -o '[^/ ]*\.so[.0-9]*$' /proc/$ATL/maps 2>/dev/null | sort -u | wc -l) libraries"
	  } >> "$L" 2>&1 ) < /dev/null > /dev/null 2>&1 &
fi
@LOG_TRIM@
# a GPU whose driver refuses GTK's programs paints nothing, and the window shows what was in the memory before. The app
# itself runs on, so it is ended here and the rule below starts it again on the CPU.
if [ "$GPUENV" = ATL_GPU_WL=1 ]; then
	case " $EXTRA" in *" ATL_GL=lg "*) ;; *)
		( for t in 5 5 10 20; do
			sleep $t
			kill -0 $ATL 2>/dev/null || exit 0
			if grep -a -q "Failed to load shader program" "$R/app.log" 2>/dev/null; then
				o "the TV's GPU driver refuses GTK's programs"
				kill $ATL; sleep 2; kill -9 $ATL
				exit 0
			fi
		done ) < /dev/null > /dev/null 2>&1 &
	esac
fi
( while sleep 60; do trim; cbetrim; [ "$GPUENV" = ATL_GPU_WL=1 ] && rm -f "$R/gpu-failed"; done ) < /dev/null > /dev/null 2>&1 &
TRIM=$!
# the helper must not outlive the app: one stuck in NDL holds the TV's only video decoder
vstop() { [ -n "$VDEC" ] || return; kill $VDEC 2>/dev/null; i=0; while kill -0 $VDEC 2>/dev/null && [ $i -lt 30 ]; do sleep 0.2; i=$((i+1)); done; kill -9 $VDEC 2>/dev/null; rm -f "$V" "$V.a" "$V.awake" "$V.playing" "$V.winid" "$V.winid.region"; }
stop() { o "$1"; rec "{\"ev\": \"end\", \"t\": $(date +%s), \"up\": $(up), \"how\": \"closed (stopped by webOS: $1)\"}"; kill $TRIM 2>/dev/null; kill $ATL 2>/dev/null; sleep 1; kill -9 $ATL 2>/dev/null; kill $SHIM 2>/dev/null; vstop; exit 0; }
trap 'stop TERM' TERM
trap 'stop INT' INT
trap 'stop HUP' HUP
wait $SHIM
o "shim exited rc=$?"
if kill -0 $ATL 2>/dev/null; then
	rec "{\"ev\": \"end\", \"t\": $(date +%s), \"up\": $(up), \"how\": \"the window helper (xdgshim) ended first\"}"
	BADEND=1
	kill $ATL 2>/dev/null
	wait $ATL 2>/dev/null
	o "ATL exited rc=$?"
else
	wait $ATL 2>/dev/null
	RC=$?
	[ $RC -ne 0 ] && BADEND=1
	o "ATL exited rc=$RC"
	rec "{\"ev\": \"end\", \"t\": $(date +%s), \"up\": $(up), \"rc\": $RC}"
fi
kill $TRIM 2>/dev/null
vstop
# ATL closed the app itself because the TV was about to run out of memory (ATLMemoryGuard): webOS would have restarted
# the whole TV. Say so, the app just disappeared otherwise
if tail -n 200 "$R/app.log" 2>/dev/null | grep -a -q "ATLMemory: closing the app"; then
	o "closed by ATL: the TV was out of memory"
	toast "ATL WebOS: $(title) was closed because the TV ran out of memory. Closing other apps leaves it more room."
fi
# the web engine's automatic window test (webOS 11.2 hides the app when the page's window joins it; native/atlcbe
# autotry): the helper wrote "shown <n> <uptime> <name>" to run/cbe/autotry.txt. Hidden by webOS within 8 s of that
# -> "result <n> hidden" and the app starts again with the next setting (up to 8 times per open); on screen for
# 15 s -> "result <n> ok", which the helper keeps from then on
AT=$R/cbe/autotry.txt
if [ -f "$AT" ]; then
	LS=$(grep '^shown ' "$AT" | tail -n 1)
	TI=$(echo "$LS" | cut -d' ' -f2); TT=$(echo "$LS" | cut -d' ' -f3); TN=$(echo "$LS" | cut -d' ' -f4-)
	if [ -n "$TI" ] && ! grep -q "^result $TI " "$AT"; then
		MIN=$(awk -v t="$TT" '/ window minimized/ { if ($2 + 0 >= t - 1 && $2 + 0 <= t + 8) { print $2; exit } }' "$R/shim.log" 2>/dev/null)
		if [ -n "$MIN" ]; then
			echo "result $TI hidden" >> "$AT"
			o "web engine window test: setting $TI ($TN) hidden by webOS after $(awk -v a="$TT" -v b="$MIN" 'BEGIN { printf "%.1f", b - a }') s"
			if [ "${ATL_AUTOTRY_N:-0}" -lt 8 ]; then
				ATL_AUTOTRY_N=$((${ATL_AUTOTRY_N:-0} + 1)); export ATL_AUTOTRY_N
				o "web engine window test: starting again with the next setting"
				exec sh "$0" "$@"
			fi
		elif awk -v a="$TT" -v b="$(up)" 'BEGIN { exit !(b - a >= 15) }'; then
			echo "result $TI ok" >> "$AT"
			o "web engine window test: setting $TI ($TN) stayed on screen: kept for this app"
		fi
	fi
fi
# a crash or failure within a minute on the GPU: the app starts again on the CPU. The first time (run/gpu-failed) the
# next start tries the GPU again, a second failure in a row turns it off for the app (run/gpu-off). The Wayland-window
# GPU path (Mali), or any GPU start where GTK lost the display at its first GL flush (LG C1, webOS 6.5.3: "Error
# flushing display: Invalid argument"). Not when the app's own code failed: a missing ATL native (UnsatisfiedLinkError)
# or a JNI abort ends the app on the CPU too (issue #17), and so does its own uncaught exception (exit code 10),
# unless that is about EGL or OpenGL
early() { awk -v a="$GT0" -v b="$(up)" 'BEGIN { exit !(b - a < 60) }'; }
if [ -n "${BADEND:-}" ] && [ "$GPUENV" = ATL_GPU_WL=1 ] && grep -a -q -E "GPU through the Wayland window|Error flushing display|Failed to load shader program" "$R/app.log" 2>/dev/null &&
   ! grep -a -q -E "ATL: root cause .*UnsatisfiedLinkError|JNI DETECTED ERROR|Failed anonymous mmap|heap.cc:[0-9]+\] Check failed" "$R/app.log" 2>/dev/null &&
   ! { [ "${RC:-}" = 10 ] && grep -a -q "hacky_uncaught_exception_handler: Thread" "$R/app.log" &&
       ! sed -n '/hacky_uncaught_exception_handler: Thread/,$p' "$R/app.log" | grep -a -q -E "EGL|egl[A-Z]|GLES|GLException|opengl|OpenGL|Error flushing display"; } &&
   early; then
	if [ -f "$R/gpu-failed" ]; then
		printf '%s\n' "$GPUVER" > "$R/gpu-off"
		rm -f "$R/gpu-failed"
		o "ended within a minute on the GPU again: GPU off for this app, starting it again on the CPU"
	else
		: > "$R/gpu-failed"
		o "ended within a minute on the GPU: starting it again on the CPU, the next start tries the GPU"
	fi
	toast "ATL WebOS: $(title) could not draw with the TV's GPU. Starting it again without the GPU."
	ATL_GPU_SKIP=1; export ATL_GPU_SKIP
	exec sh "$0" "$@"
fi
# the same early end on the CPU: the GPU was not the cause, so the next start may use it again
if [ "${RC:-0}" -ne 0 ] && [ "$GPUENV" = ATL_GPU_WL=0 ] && early; then
	rm -f "$R/gpu-off" "$R/gpu-failed"
	o "ended within a minute on the CPU too: GPU on again for this app from its next start"
fi
