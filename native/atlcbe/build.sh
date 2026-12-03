#!/bin/sh
# build.sh OUT: libatlcbe.so (the web engine helper, loaded by atlvdec = the app's bin/run). Debian stretch armel
# (glibc 2.24, g++ 6) like atlvdec, so it loads on webOS 4 too; C++11; the TV's own libstdc++ at run time.
set -e
S=$(cd "$(dirname "$0")" && pwd)
O=$(mkdir -p "${1:-$S/out}" && cd "${1:-$S/out}" && pwd)
docker run --rm -v "$S":/s:ro -v "$O":/o debian:stretch-slim sh -c '
set -e
sed -i "s|http://deb.debian.org|http://archive.debian.org|g; s|http://security.debian.org|http://archive.debian.org|g" /etc/apt/sources.list
apt-get -o Acquire::Check-Valid-Until=false update -qq >/dev/null 2>&1 || true
apt-get -o Acquire::Check-Valid-Until=false install -y -qq g++-arm-linux-gnueabi >/dev/null 2>&1
arm-linux-gnueabi-g++ -std=gnu++11 -O2 -Wall -march=armv7-a -mfpu=neon -mfloat-abi=softfp -mthumb -fPIC -shared \
    -fvisibility=hidden -o /o/libatlcbe.so /s/atlcbe.cc -ldl -lpthread
arm-linux-gnueabi-strip /o/libatlcbe.so
echo "versions needed by libatlcbe.so:"; arm-linux-gnueabi-objdump -T /o/libatlcbe.so | grep -oE "(GLIBC|GLIBCXX|CXXABI)_[0-9.]+" | sort -uV | tr "\n" " "; echo
chown $(stat -c %u:%g /o) /o/*'
ls -l "$O/libatlcbe.so"
