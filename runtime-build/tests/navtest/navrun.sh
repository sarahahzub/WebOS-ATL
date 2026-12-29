#!/bin/sh
# navrun.sh APK OUT: presses the arrows, OK, BACK and TAB through every screen of navtest.apk; K = a key sent, NT = what the app saw
# Needs Xvfb, xdotool and input/xkey.c built as $XKEY (default /tmp/xkey) on a machine that runs the armel runtime;
# RT is the runtime (default /opt/nrav/rt).
APK=$1; OUT=$2; RT=${RT:-/opt/nrav/rt}; XKEY=${XKEY:-/tmp/xkey}; HERE=$(cd "$(dirname "$0")" && pwd); export DISPLAY=${DISPLAY:-:97}
JIT="-X -Xjitinitialsize:64M -X -Xjitmaxsize:64M"  # never reused: qemu-user runs the old code of reused memory (crashes)
pgrep Xvfb >/dev/null || { setsid Xvfb $DISPLAY -screen 0 1920x1080x24 >/dev/null 2>&1 </dev/null & sleep 2; }
H=/tmp/navtest-run; rm -rf $H; mkdir -p $H/app $H/home $H/data; cp "$APK" $H/app/app.apk
end() { pkill -KILL -f "navtest-run/app/app.apk"; tr -cd '[:print:]\t\n' < $H/app.log | grep -aE "$1" > "$OUT"; }
env -u WAYLAND_DISPLAY $NENV GDK_BACKEND=x11 HOME=$H/home ANDROID_APP_DATA_DIR=$H/data GSK_RENDERER=cairo ATL_GL=sw ATL_IS_TELEVISION=1 ATL_DENSITY=160 GIO_EXTRA_MODULES= setsid sh $RT/AppRun $JIT -w 1920 -h 1080 $H/app/app.apk >> $H/app.log 2>&1 </dev/null &
n=0; while [ $n -lt 60 ] && ! grep -aq "NT READY" $H/app.log; do sleep 1; n=$((n+1)); done; sleep 2
xdotool windowfocus $(xdotool search --onlyvisible --name . | tail -1); xdotool mousemove 1910 1070
k() { for c in "$@"; do case $c in U) c=111;; D) c=116;; L) c=113;; R) c=114;; O) c=36;; B) c=9;; T) c=23;; esac; case $c in w*) sleep ${c#w}; continue;; esac; echo "K $c" >> $H/app.log; case $c in h*) $XKEY ${c#h} 1500;; *) $XKEY $c 80;; esac; sleep ${GAP:-0.45}; done; }
s() { echo "NT ===== $1" >> $H/app.log; $XKEY $2 60; sleep 1.2; }
s "0 grid" 19; k D D R R U L
s "1 remove" 10; k R D O R O D
s "2 disable" 11; k R D O R L O D
s "3 hide" 12; k R D O R O D
s "4 list" 13; k D D D D O U U U D D D D D D D D D D h116 h111
s "5 form" 14; k D D O D O U U U T T T
s "6 hrow" 15; k R R R R R R R R L D U
s "7 widgets" 16; k D D R R L U D D O w0.8 D O w0.8 O w0.8 U O w0.8 D O D D O D O U
s "8 dialog" 17; k D O R O O w0.5 D O D O w0.5 D O w0.5 D O w0.5 D O w0.5 B w0.5 D
s "9 ids" 18; k R L D U L D
s "A scrolltext" 38; k D D D D w1 D D U
s "B loading" 56; k w1.2 D R
s "C replace" 54; k D D O D R O
s "D menu" 40; k D D O w0.5 D O w0.5 D
s "E grid" 26; k D R R D D D D O U U U U U
s "F long" 41; k h36 O D
s "G layout" 42; k D O w0.8 D O w0.8 D O D R R L D O w0.8 D O w0.8 D O w0.8
s "H rows" 43; k D D w1 O w1 D w1 O w1 D w1 O w1 U w1 O w1 B O w1 O w1 D w1 O w1 D w1 L w1 O w1 U w1 L w1 O w1 L w1 D w1 R w1 D w1 O
end '^ *(NT|K) '
# how often a held key repeats depends on the machine: what a hold does is left out
awk '/NT =====/{h=0} /^ *K h/{h=1} !h' "$OUT" | diff "$HERE/expected.txt" - && echo PASS || { echo FAIL; exit 1; }
