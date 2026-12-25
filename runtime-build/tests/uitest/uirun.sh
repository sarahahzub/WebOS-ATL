# uirun.sh APK PKG: run a screen-test APK, screenshot after READY, print its TILE lines
# UISIZE= starts it without a window size
APK=$1; PKG=$2; M=/opt/nrav; D=97; T=40
pgrep -f "Xvfb :$D " >/dev/null || { setsid /usr/bin/Xvfb :$D -screen 0 1920x1200x24 >/dev/null 2>&1 < /dev/null & sleep 1; }
export DISPLAY=:$D
H=/tmp/uirun-$PKG; rm -rf $H; mkdir -p $H/app $H/home $H/data
cp $APK $H/app/app.apk; printf "PKG=$PKG\nAPK=app.apk\nLEANBACK=1\nDPAD=keys\n" > $H/app/apk.conf
env -u WAYLAND_DISPLAY GDK_BACKEND=x11 HOME=$H/home ANDROID_APP_DATA_DIR=$H/data GSK_RENDERER=cairo ATL_GL=sw \
  ATL_IS_TELEVISION=1 ATL_DENSITY=320 LD_PRELOAD=$M/bin/atlfix32.so WEBOSATL_RUNTIME=$M/rt GIO_EXTRA_MODULES= \
  timeout -s KILL $T sh $M/rt/AppRun ${UISIZE--w 1920 -h 1080} $H/app/app.apk > $H/app.log 2>&1 &
n=0; while [ $n -lt 35 ] && ! grep -aq "UITEST.*READY" $H/app.log 2>/dev/null; do sleep 1; n=$((n+1)); done
sleep 1; xwd -root -display :$D -silent > $H/shot.xwd; convert $H/shot.xwd /tmp/uishot-$PKG.png
grep -ao "UITEST.*" $H/app.log | tr -d '\r'
pkill -KILL -f "uirun-$PKG/app/app.apk" 2>/dev/null; true
