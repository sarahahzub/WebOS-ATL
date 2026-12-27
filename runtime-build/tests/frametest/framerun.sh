#!/bin/sh
# framerun.sh APK OUT [ATL OPTIONS]: an animation runs once per frame of the window, and little of the time goes to the GC
# Needs Xvfb on a machine that runs the armel runtime; RT is the runtime (default /opt/nrav/rt), NENV its environment.
APK=$1; OUT=$2; shift 2; RT=${RT:-/opt/nrav/rt}; export DISPLAY=${DISPLAY:-:97}
JIT="-X -Xjitinitialsize:64M -X -Xjitmaxsize:64M"  # never reused: qemu-user runs the old code of reused memory (crashes)
[ -e /tmp/.X11-unix/X${DISPLAY#:} ] || { setsid Xvfb $DISPLAY -screen 0 1920x1080x24 >/dev/null 2>&1 </dev/null & sleep 2; }
H=/tmp/frametest-run; rm -rf $H; mkdir -p $H/app $H/home $H/data; cp "$APK" $H/app/app.apk
env -u WAYLAND_DISPLAY ATL_FRAME_STATS=1 ATL_SKIA=1 $NENV GDK_BACKEND=x11 HOME=$H/home ANDROID_APP_DATA_DIR=$H/data GSK_RENDERER=cairo ATL_GL=sw ATL_IS_TELEVISION=1 GIO_EXTRA_MODULES= setsid sh $RT/AppRun $JIT "$@" -w 1920 -h 1080 $H/app/app.apk >> $H/app.log 2>&1 </dev/null & APP=$!
n=0; while [ $n -lt ${WAIT:-120} ] && kill -0 $APP 2>/dev/null && ! grep -aq "FT END" $H/app.log; do sleep 1; n=$((n+1)); done
grep -aq "FT END" $H/app.log || { echo "FAIL the frames stopped"; pkill -KILL -f "frametest-run/app/app.apk"; exit 1; }
pkill -KILL -f "frametest-run/app/app.apk"
tr -cd '[:print:]\t\n' < $H/app.log > "$OUT.log"
grep -aq "FT layer kept true" "$OUT.log" || { echo "FAIL a recorded layer is not kept"; exit 1; }
grep -aq "FT layer change drawn true" "$OUT.log" || { echo "FAIL a view is not drawn again when only its layer changed"; exit 1; }
grep -a '^ *AtlFrames' "$OUT.log" | tail -n +4 | awk '{ms+=$2; f+=$4; p+=$7; l+=$9; w+=$17*$4; k+=$25; for(i=1;i<=NF;i++) if($i=="GCs"){g+=$(i-1); gm+=$(i+1)}}
	END {if (!ms) {print "FAIL no AtlFrames lines"; exit 1}
	printf "%.1f app frames/s, %.1f painted/s, %.1f late/s, %.2f GCs/s, GC %.1f%% of the time\n", f*1000/ms, p*1000/ms, l*1000/ms, g*1000/ms, gm*100/ms
	ok = f <= p*1.1 && gm*100/ms < 12; print ok ? "PASS" : "FAIL"; exit !ok}' | tee "$OUT"
