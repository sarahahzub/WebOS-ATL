#!/bin/sh
# keyrun-kt.sh APK PKG OUT [M] (inside the harness): start keytest (or backtest) on runtime M (default /opt/nrav) under
# Xvfb :91, wait for its READY line, then play a fixed list of key and pointer steps with xdotool. OUT gets app.log and
# steps.txt ("<log line count> <step name>" written before each step, so a step's events are the lines after it).
APK=$1; PKG=$2; OUT=$3; M=${4:-/opt/nrav}; D=91; STEPS=${STEPS:-kt}
pgrep -f "Xvfb :$D " >/dev/null || { setsid /usr/bin/Xvfb :$D -screen 0 1920x1080x24 -nolisten tcp >/dev/null 2>&1 < /dev/null & sleep 1; }
export DISPLAY=:$D
H=/tmp/kt-$PKG; rm -rf $H $OUT; mkdir -p $H/app $H/home $H/data $OUT
cp $APK $H/app/app.apk; printf "PKG=$PKG\nAPK=app.apk\nLEANBACK=1\nDPAD=keys\n" > $H/app/apk.conf
env -u WAYLAND_DISPLAY GDK_BACKEND=x11 HOME=$H/home ANDROID_APP_DATA_DIR=$H/data GSK_RENDERER=cairo ATL_GL=sw \
  ATL_IS_TELEVISION=1 ATL_DENSITY=160 LD_PRELOAD=$M/bin/atlfix32.so WEBOSATL_RUNTIME=$M/rt GIO_EXTRA_MODULES= $KT_ENV \
  timeout -s KILL 240 sh $M/rt/AppRun -w 1920 -h 1080 $H/app/app.apk > $H/app.log 2>&1 &
n=0; while [ $n -lt 60 ] && ! grep -aq "KT READY\|BT READY" $H/app.log 2>/dev/null; do sleep 1; n=$((n+1)); done
sleep 2
W=$(for w in $(xdotool search --onlyvisible --name "." 2>/dev/null); do nm=$(xdotool getwindowname $w 2>/dev/null); [ "$nm" = android-translation-layer ] && continue; g=$(xdotool getwindowgeometry $w 2>/dev/null | awk '/Geometry/ {split($2, a, "x"); print a[1] * a[2]}'); echo "$g $w"; done | sort -rn | head -1 | cut -d' ' -f2)
[ -n "$W" ] && { xdotool windowmove $W 0 0; xdotool windowsize $W 1920 1080; sleep 1; xdotool windowfocus $W; } 2>/dev/null
xdotool mousemove 1910 1070
step() { echo "$(grep -ac . $H/app.log) $*" >> $OUT/steps.txt; }
# keys by X keycode (evdev code + 8): /root/xkey CODE HOLD_MS presses and releases one key
k() { /root/xkey $1 ${2:-150}; sleep ${3:-0.6}; }
DOWN=116; UP=111; LEFT=113; RIGHT=114; OK=36; ESC=9
if [ "$STEPS" = kt ]; then
  step "two Down taps 0.6 s apart, Up, Right"; k $DOWN; k $DOWN; k $UP; k $RIGHT
  step "tap OK 150 ms"; k $OK 150
  step "hold OK 3 s"; k $OK 3000
  step "hold Right 2 s"; k $RIGHT 2000
  step "Left Left Right (back to B4)"; k $LEFT; k $LEFT; k $RIGHT
  step "Back (Escape) press+release in one request"; k $ESC 0 0.8
  step "Back (Escape) tap"; k $ESC
  step "Back (evdev 158 KEY_BACK) tap"; k 166
  step "OK as evdev 28 tap (Return)"; k $OK
  step "media: playpause play pause stop ff rew next prev"; for c in 172 215 127 136 216 176 171 173; do k $c; done
  step "menu (evdev 139), exit (evdev 174)"; k 147; k 182
  step "digits 1 5 9, letter a"; k 10; k 14; k 18; k 38
  step "page up, page down"; k 112; k 117
  step "unknown keys: F13 (evdev 183), F15 (evdev 185)"; k 191; k 193
  step "pointer: move over B0 then B1"; xdotool mousemove 640 400; sleep 0.8; xdotool mousemove 960 400; sleep 0.8
  step "pointer: click B1"; xdotool click 1; sleep 0.8
  step "Down after the click"; k $DOWN
  step "wheel: 3 down, 2 up"; for b in 5 5 5 4 4; do xdotool click $b; sleep 0.3; done; sleep 0.5
  step "wheel: right, left"; xdotool click 7; sleep 0.4; xdotool click 6; sleep 0.8
else
  step "OK: open B"; k $OK
  step "Back in B (tap)"; k $ESC 150 1
  step "Down, OK: dialog"; k $DOWN; k $OK 150 1
  step "Back on the dialog"; k $ESC 150 1
  step "Down Down, OK: open C (back callback)"; k $DOWN; k $DOWN; k $OK 150 1
  step "Back in C (first)"; k $ESC 150 1
  step "Back in C (second)"; k $ESC 150 1
  step "Up x3, OK: open B again"; k $UP; k $UP; k $UP; k $OK 150 1
  step "Back in B, press+release in one request"; k $ESC 0 1
  step "Back on A itself"; k $ESC 150 1
fi
step "end"
sleep 1
for p in $(ls /proc | grep '^[0-9]*$'); do grep -qa "HOME=$H/home" /proc/$p/environ 2>/dev/null && kill -9 $p 2>/dev/null; done
tr -cd "[:print:]\t\n" < $H/app.log > $OUT/app.log; rm -rf $H
echo "done: $(grep -c . $OUT/steps.txt) steps, $(grep -ac '^KT \|^BT ' $OUT/app.log) test lines"
