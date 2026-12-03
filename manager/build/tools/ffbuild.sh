#!/bin/sh
# decoder-only FFmpeg 7.1.5 for the armel runtime (no encoders, no external libs except dav1d)
set -e
cd /tmp/ffb && rm -rf ffmpeg-7.1.5 out && tar xJf ffmpeg-7.1.5.tar.xz && cd ffmpeg-7.1.5
S=/tmp/ffsys/root; mkdir -p /tmp/ffsys/lib
ln -sfn "/usr/lib/arm-linux-gnueabi/$(readlink "$S/usr/lib/arm-linux-gnueabi/libdav1d.so")" /tmp/ffsys/lib/libdav1d.so
sed "s#^prefix=.*#prefix=$S/usr#; s#^libdir=.*#libdir=/tmp/ffsys/lib#" $S/usr/lib/arm-linux-gnueabi/pkgconfig/dav1d.pc > /tmp/ffsys/lib/dav1d.pc
export PKG_CONFIG_LIBDIR=/tmp/ffsys/lib:/usr/lib/arm-linux-gnueabi/pkgconfig
./configure --prefix=/usr --libdir=/usr/lib --enable-cross-compile --cross-prefix=arm-linux-gnueabi- \
  --arch=arm --target-os=linux --pkg-config=pkg-config --extra-version=atl-dec \
  --enable-shared --disable-static --enable-pic --disable-programs --disable-doc \
  --disable-autodetect --enable-iconv --enable-zlib --enable-bzlib --enable-lzma --enable-libdav1d \
  --disable-encoders --disable-muxers --disable-avdevice --disable-postproc --disable-devices \
  --disable-hwaccels --disable-indevs --disable-outdevs \
  --extra-cflags="-O2 -fstack-protector-strong -D_FORTIFY_SOURCE=2" --extra-ldflags="-Wl,-z,relro -Wl,-z,now" \
  > /tmp/ffb/configure.log 2>&1 || { tail -20 /tmp/ffb/configure.log; exit 1; }
grep -E "^(ARCH|big-endian|runtime cpu|ARMv5TE|ARMv6|ARMv6T2|VFP|NEON|External libraries)" -A1 /tmp/ffb/configure.log | head -20 > /tmp/ffb/cfg-summary.txt || true
make -j4 > /tmp/ffb/make.log 2>&1
make install DESTDIR=/tmp/ffb/out > /tmp/ffb/install.log 2>&1
cd /tmp/ffb/out/usr/lib && for f in lib*.so.*.*.*; do arm-linux-gnueabi-strip --strip-unneeded $f; done
ls -la /tmp/ffb/out/usr/lib
echo FFDONE
