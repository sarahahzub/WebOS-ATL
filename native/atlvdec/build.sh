#!/bin/sh
# Build atlvdec on Oracle: armel (soft-float EABI5: the webOS userland is
# soft-float) for the TV (docker debian:stretch-slim cross gcc; dynamic glibc, only symbols <= GLIBC_2.24, so it
# loads on webOS 4.0+; bookworm's glibc 2.36 binds dlopen/dlsym to GLIBC_2.34 and fcntl to GLIBC_2.28) and native
# aarch64 bench tools (stub NDL).
#   sh native/atlvdec/build.sh -> native/out/{atlvdec,feedtest-arm,atlvdec-stub,feedtest}
set -e
S=$(cd "$(dirname "$0")" && pwd)
O=$S/../out
mkdir -p "$O"
docker run --rm -v "$S":/s -v "$O":/o debian:stretch-slim sh -c '
set -e
sed -i "s|http://deb.debian.org|http://archive.debian.org|g; s|http://security.debian.org|http://archive.debian.org|g" /etc/apt/sources.list
apt-get -o Acquire::Check-Valid-Until=false update -qq >/dev/null 2>&1 || true
apt-get -o Acquire::Check-Valid-Until=false install -y -qq gcc-arm-linux-gnueabi libc6-dev-armel-cross >/dev/null 2>&1
CC="arm-linux-gnueabi-gcc -O2 -Wall -static-libgcc"
arm-linux-gnueabi-gcc -O2 -Wall -march=armv8-a+crc -marm -c /s/tgvm_crc_arm.c -o /tmp/tgvm_crc_arm.o
$CC -rdynamic -march=armv7-a -mfpu=neon -mfloat-abi=softfp -mthumb -DTGVM_HAVE_ARM_CRC -o /o/atlvdec /s/atlvdec.c /s/sf.c /s/acb.c /s/caps.c /s/ssguard.c /s/tg_vm.c /tmp/tgvm_crc_arm.o -ldl -lpthread
$CC -static -o /o/feedtest-arm /s/feedtest.c
arm-linux-gnueabi-strip /o/atlvdec /o/feedtest-arm
echo "glibc symbols needed by atlvdec:"; arm-linux-gnueabi-objdump -T /o/atlvdec | grep -o "GLIBC_[0-9.]*" | sort -uV | tr "\n" " "; echo
if arm-linux-gnueabi-objdump -T /o/atlvdec | grep -q "GLIBC_2\.\(2[5-9]\|[3-9][0-9]\)"; then echo "atlvdec needs glibc > 2.24" >&2; exit 1; fi
chown $(stat -c %u:%g /o) /o/*'
gcc -O2 -Wall -DNDL_STUB -DSF_STUB -rdynamic -o "$O/atlvdec-stub" "$S/atlvdec.c" "$S/sf.c" "$S/acb.c" "$S/caps.c" "$S/ssguard.c" "$S/tg_vm.c" "$S/ndl_stub.c" "$S/sf_stub.c" -ldl -lpthread
gcc -O2 -Wall -o "$O/feedtest" "$S/feedtest.c"
file "$O/atlvdec" "$O/feedtest-arm"
