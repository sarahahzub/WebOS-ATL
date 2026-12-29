#!/bin/sh
# hwrun.sh APK OUT: what an app learns about the hardware, with a fake USB webcam in sysfs, a decoder that takes 4K, and a
# network cable that is pulled out before Wi-Fi comes up
# Needs Xvfb, xdotool and input/xkey.c built as $XKEY (default /tmp/xkey) on a machine that runs the armel runtime;
# RT is the runtime (default /opt/nrav/rt).
APK=$1; OUT=$2; RT=${RT:-/opt/nrav/rt}; XKEY=${XKEY:-/tmp/xkey}; HERE=$(cd "$(dirname "$0")" && pwd); export DISPLAY=${DISPLAY:-:97}
JIT="-X -Xjitinitialsize:64M -X -Xjitmaxsize:64M"  # never reused: qemu-user runs the old code of reused memory (crashes)
pgrep Xvfb >/dev/null || { setsid Xvfb $DISPLAY -screen 0 1920x1080x24 >/dev/null 2>&1 </dev/null & sleep 2; }
H=/tmp/hwtest-run; rm -rf $H; mkdir -p $H/app $H/home $H/data; cp "$APK" $H/app/app.apk
end() { pkill -KILL -f "hwtest-run/app/app.apk"; tr -cd '[:print:]\t\n' < $H/app.log | grep -aE "$1" > "$OUT"; }
mkdir -p $H/usb $H/dev/1-1/1-1:1.0 $H/dev/1-1/1-1:1.1 $H/dev/usb1
w() { printf '%s\n' "$2" > $H/dev/$1; }
w 1-1/busnum 1; w 1-1/devnum 5; w 1-1/idVendor 046d; w 1-1/idProduct 0825; w 1-1/bDeviceClass ef; w 1-1/product "Webcam C270"; w 1-1/1-1:1.0/bInterfaceClass 0e; w 1-1/1-1:1.1/bInterfaceClass 01
# device 18 bytes, configuration 9, interface 0 (video) with bulk IN 0x81 and OUT 0x02, interface 1 (audio)
D='\022\001\000\002\357\002\001\100\155\004\045\010\000\000\000\000\000\001\011\002\051\000\002\001\000\200\372\011\004\000\000\002\016\001\000\000\007\005\201\002\000\002\000\007\005\002\002\000\002\000\011\004\001\000\000\001\001\000\000'
printf "$D" > $H/dev/1-1/descriptors
. "$HERE/../rooted.sh"  # a rooted TV; ATL_USB=0 or ATL_ROOTD= in NENV: not
mkdir -p $H/root/dev/bus/usb/001; printf "$D" > $H/root/dev/bus/usb/001/005; root_helper 1
gcc -shared -fPIC -o $H/fakeusb.so "$HERE/fakeusb.c" || exit 1
w usb1/busnum 1; w usb1/devnum 1; w usb1/idVendor 1d6b; w usb1/idProduct 0002; w usb1/bDeviceClass 09
ln -s $H/dev/1-1 $H/usb/189:4; ln -s $H/dev/usb1 $H/usb/189:0
mkdir -p $H/net/eth0 $H/net/wlan0/wireless
route() { printf 'Iface\tDestination\tGateway\tFlags\tRefCnt\tUse\tMetric\tMask\tMTU\tWindow\tIRTT\n' > $H/r; [ -z "$1" ] || printf '%s\t00000000\t0101A8C0\t0003\t0\t0\t0\t00000000\t0\t0\t0\n' $1 >> $H/r; mv $H/r $H/route; }
route eth0
echo '{"webos":10,"backend":"starfish","video":{"hevc":{"w":3840,"h":2160,"fps":60}}}' > $H/caps.json
env -u WAYLAND_DISPLAY LD_PRELOAD=$H/fakeusb.so ATL_USB=1 ATL_ROOTD=$H/root/s ATL_LEANBACK=1 $NENV ATL_NET_ROUTE=$H/route ATL_NET_SYSFS=$H/net ATL_AWAKE=$H/awake ATL_HWDEC=1 ATL_HWDEC_4K=1 ATL_HWDEC_SOCK=$H/none ATL_HWDEC_CAPS=$H/caps.json ATL_USB_SYSFS=$H/usb GDK_BACKEND=x11 HOME=$H/home ANDROID_APP_DATA_DIR=$H/data GSK_RENDERER=cairo ATL_GL=sw ATL_IS_TELEVISION=1 ATL_DENSITY=160 GIO_EXTRA_MODULES= setsid sh $RT/AppRun $JIT -w 1920 -h 1080 $H/app/app.apk >> $H/app.log 2>&1 </dev/null &
n=0; while [ $n -lt 70 ] && ! grep -aq "HT END" $H/app.log; do sleep 1; n=$((n+1)); done
route; sleep 7; route wlan0; sleep 7
end 'HT |Exception|SIGSEGV'
LC_ALL=C sort "$OUT" | diff "$HERE/expected.txt" - && echo PASS || { echo FAIL; exit 1; }  # callbacks come in no fixed order
