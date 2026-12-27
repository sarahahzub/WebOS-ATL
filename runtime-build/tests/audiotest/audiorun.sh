#!/bin/sh
# audiorun.sh APK OUT: players that open, play and release sound at the same time, against a real PulseAudio server
# Needs Xvfb and pulseaudio on a machine that runs the armel runtime; RT is the runtime (default /opt/nrav/rt).
APK=$1; OUT=$2; RT=${RT:-/opt/nrav/rt}; export DISPLAY=${DISPLAY:-:97}
JIT="-X -Xjitinitialsize:64M -X -Xjitmaxsize:64M"  # never reused: qemu-user runs the old code of reused memory (crashes)
[ -e /tmp/.X11-unix/X${DISPLAY#:} ] || { setsid Xvfb $DISPLAY -screen 0 1920x1080x24 >/dev/null 2>&1 </dev/null & sleep 2; }
H=/tmp/audiotest-run; rm -rf $H; mkdir -p $H/app $H/home $H/data; cp "$APK" $H/app/app.apk
HOME=$H/home pulseaudio -n --daemonize=no --exit-idle-time=-1 --disallow-exit --use-pid-file=no -L "module-native-protocol-unix socket=$H/pulse auth-anonymous=1" \
	-L "module-null-sink rate=48000" > $H/pulse.log 2>&1 & PA=$!
n=0; while [ ! -S $H/pulse ] && [ $n -lt 40 ]; do sleep 0.5; n=$((n+1)); done
env -u WAYLAND_DISPLAY $NENV PULSE_SERVER=unix:$H/pulse GDK_BACKEND=x11 HOME=$H/home ANDROID_APP_DATA_DIR=$H/data GSK_RENDERER=cairo ATL_GL=sw ATL_IS_TELEVISION=1 GIO_EXTRA_MODULES= setsid sh $RT/AppRun $JIT -w 1920 -h 1080 $H/app/app.apk >> $H/app.log 2>&1 </dev/null & APP=$!
n=0; while [ $n -lt ${WAIT:-400} ] && kill -0 $APP 2>/dev/null && ! grep -aq "AT END" $H/app.log; do sleep 1; n=$((n+1)); done
pkill -KILL -f "audiotest-run/app/app.apk"; kill $PA
tr -cd '[:print:]\t\n' < $H/app.log > "$OUT.log"
grep -aE '^AT |invalid|corrupt|Fatal signal|Assertion|Thread: |SIGSEGV' "$OUT.log" > "$OUT"; cat "$OUT"
grep -aq "AT ok both" "$OUT" && ! grep -aqE 'FAIL|Fatal|invalid|corrupt' "$OUT" && echo PASS || { echo FAIL; exit 1; }
