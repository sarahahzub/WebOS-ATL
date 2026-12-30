#!/bin/sh
# padrun.sh APK OUT: plays two fake controllers (fakepad.py: sysfs files and FIFOs; fakeabs.c answers the ioctls)
# Needs Xvfb, xdotool and input/xkey.c built as $XKEY (default /tmp/xkey) on a machine that runs the armel runtime;
# RT is the runtime (default /opt/nrav/rt).
APK=$1; OUT=$2; RT=${RT:-/opt/nrav/rt}; XKEY=${XKEY:-/tmp/xkey}; HERE=$(cd "$(dirname "$0")" && pwd); export DISPLAY=${DISPLAY:-:97}
JIT="-X -Xjitinitialsize:64M -X -Xjitmaxsize:64M"  # never reused: qemu-user runs the old code of reused memory (crashes)
pgrep Xvfb >/dev/null || { setsid Xvfb $DISPLAY -screen 0 1920x1080x24 >/dev/null 2>&1 </dev/null & sleep 2; }
H=/tmp/padtest-run; rm -rf $H; mkdir -p $H/app $H/home $H/data; cp "$APK" $H/app/app.apk
end() { pkill -KILL -f "padtest-run/app/app.apk"; tr -cd '[:print:]\t\n' < $H/app.log | grep -aE "$1" > "$OUT"; }
D=$H/in; gcc -shared -fPIC -o $H/fakeabs.so "$HERE/fakeabs.c" -ldl || exit 1
f() { timeout 10 python3 $HERE/fakepad.py $D "$@"; }
# ROOTED=1: there is no node for the app; the root helper has them
if [ -n "$ROOTED" ]; then
	. "$HERE/../rooted.sh"; mkdir -p $H/root/dev/input $D; ln -s $H/root/dev/input $D/dev; root_helper 0
	NENV="$NENV ATL_ROOTD=$H/root/s"; IN=/dev/input
fi
f add event0 lgrcu; f add event3 keyboard; f add event4 xbox
env -u WAYLAND_DISPLAY LD_PRELOAD=$H/fakeabs.so $NENV ATL_INPUT_SYSFS=$D/sys ATL_INPUT_DEV=${IN:-$D/dev} GDK_BACKEND=x11 HOME=$H/home ANDROID_APP_DATA_DIR=$H/data GSK_RENDERER=cairo ATL_GL=sw ATL_IS_TELEVISION=1 ATL_DENSITY=160 GIO_EXTRA_MODULES= setsid sh $RT/AppRun $JIT -w 1920 -h 1080 $H/app/app.apk >> $H/app.log 2>&1 </dev/null &
n=0; while [ $n -lt 60 ] && ! grep -aq "PT READY" $H/app.log; do sleep 1; n=$((n+1)); done; sleep 3
APPWIN=$(xdotool search --onlyvisible --name . | tail -1); xdotool windowfocus $APPWIN; xdotool mousemove 1910 1070; sleep 1
s() { echo "PT ===== $1" >> $H/app.log; shift; "$@"; sleep 0.6; }
b() { f send $1 1:$2:1 w0.1 1:$2:0; sleep 0.3; }
s "A clicks the first view" b event4 0x130
s "hat right, down" f send event4 3:16:1 w0.1 3:16:0 w0.3 3:17:1 w0.1 3:17:0 w0.3
s "A" b event4 0x130
s "left stick held right" f send event4 3:0:32767 w0.7 3:0:0 w0.3
s "B is back" b event4 0x131
s "game mode: triggers, right stick, A" b event4 0x13b
f send event4 3:2:255 w0.1 3:3:-32768 w0.1 3:5:128 w0.1 3:2:0 w0.1 3:3:0 w0.1 3:5:0 w0.1; b event4 0x130
s "stick in game mode moves no focus" f send event4 3:0:-32768 w0.3 3:0:0 w0.2
s "focus lost with the stick held: let go" f send event4 3:0:32767 w0.3
xdotool windowfocus 0; sleep 0.5  # no window has the keys
f send event4 3:0:30000 w0.3 3:0:0 w0.3
xdotool windowfocus $APPWIN; sleep 0.5; b event4 0x13b
s "second pad plugged in, its node opens later" f add event7 generic late; sleep 4; f node event7; sleep 4
s "pad 2: stick, GAS, A" f send event7 3:2:255 w0.1 3:2:128 w0.1 3:9:255 w0.1 3:9:0 w0.2; b event7 0x130
s "dialog: down down right, A opens, down, A" f send event4 3:17:1 w0.1 3:17:0 w0.3 3:17:1 w0.1 3:17:0 w0.3 3:16:1 w0.1 3:16:0 w0.3; b event4 0x130; sleep 1
f send event4 3:17:1 w0.1 3:17:0 w0.4; b event4 0x130; sleep 0.7
s "menu: X opens, down, A" b event4 0x133; f send event4 3:17:1 w0.1 3:17:0 w0.4; b event4 0x130; sleep 0.7
s "unplugged with A held" f send event4 1:0x130:1 w0.2; f unplug event4; sleep 1
s "remote still works" $XKEY 116 80; $XKEY 36 80; sleep 0.5
s "a pad that has not reported yet: Z and RZ are its right stick" f add event8 generic; sleep 4
echo "PT ===== end" >> $H/app.log
end '^ *(PT|I/AtlGame|W/AtlGame)'
grep -q 'LGE RCU' "$OUT" && { echo "FAIL: the TV's remote is taken for a controller"; exit 1; }
grep -E '===|click|item|menu|copy|let go|cannot be opened|device 4' "$OUT" | sed 's/^W[^:]*: //' | diff "$HERE/expected.txt" - && echo PASS || { echo FAIL; exit 1; }
