#!/bin/sh
# linkrun.sh RUNTIME MODE OUT (in the harness): linktest on RUNTIME with fakecbe.py standing in for the TV engine
M=$1; MODE=$2; OUT=$3; D=92; PKG=com.atl.linktest
pgrep -f "Xvfb :$D " >/dev/null || { setsid /usr/bin/Xvfb :$D -screen 0 1920x1080x24 -nolisten tcp >/dev/null 2>&1 < /dev/null & sleep 1; }
export DISPLAY=:$D
H=/tmp/lk-$MODE; rm -rf $H; mkdir -p $H/app $H/home $H/data $H/cbe
cp /root/linktest.apk $H/app/app.apk; printf "PKG=$PKG\nAPK=app.apk\nLEANBACK=1\nDPAD=keys\n" > $H/app/apk.conf
touch /usr/lib/libcbe.so   # CbeEngine.wanted() looks for the TV engine; removed again below
env -u WAYLAND_DISPLAY GDK_BACKEND=x11 HOME=$H/home ANDROID_APP_DATA_DIR=$H/data GSK_RENDERER=cairo ATL_GL=sw \
  ATL_IS_TELEVISION=1 ATL_DENSITY=160 LD_PRELOAD=$M/bin/atlfix32.so WEBOSATL_RUNTIME=$M/rt GIO_EXTRA_MODULES= \
  ATL_WEBVIEW_ENGINE=lg ATL_CBE_EXE=/root/fakecbe.py ATL_CBE_DATA=$H/cbe ATL_CBE_GROUP=linktest FAKE_MODE=$MODE \
  timeout -s KILL 70 sh $M/rt/AppRun -w 1920 -h 1080 $H/app/app.apk > $H/app.log 2>&1 &
n=0; while [ $n -lt 65 ] && ! grep -aq "LK DONE" $H/app.log 2>/dev/null; do sleep 1; n=$((n+1)); done
for p in $(ls /proc | grep '^[0-9]*$'); do grep -qa "HOME=$H/home" /proc/$p/environ 2>/dev/null && kill -9 $p 2>/dev/null; done
rm -f /usr/lib/libcbe.so
mkdir -p $OUT; tr -cd "[:print:]\n" < $H/app.log > $OUT/app-$MODE.log; cp $H/cbe/cbe.log $OUT/cbe-$MODE.log 2>/dev/null
grep -a "^LK RESULT\|CbeEngine\|link the engine" $OUT/app-$MODE.log | cut -c1-200
