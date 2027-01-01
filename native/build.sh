#!/bin/sh
# build.sh [out-dir]: the TV-side native helpers built with Debian stretch's cross compiler (docker; any host).
# Output (default native/out):
#   atlvdec      32-bit ARM soft-float  hardware video decode helper (LG NDL/Starfish) and app launcher (bin/run),
#                                       dynamic glibc <= 2.24
#   atlfix32.so  32-bit ARM soft-float  LD_PRELOAD: libpulse protocol fix, line-buffered stdout, crash backtraces
# build32.sh builds atlimg and atlglprobe in the runtime's build container; atlcbe/build.sh the web engine helper.
set -e
S=$(cd "$(dirname "$0")" && pwd)
O=$(mkdir -p "${1:-$S/out}" && cd "${1:-$S/out}" && pwd)
# atlvdec + atlfix32.so (armel, run under the TV's own loader): build against a glibc 2.24 sysroot (Debian stretch).
# Bookworm (glibc 2.36) binds dlopen/dlsym/dlerror/dladdr to GLIBC_2.34 and fcntl to GLIBC_2.28, which webOS 4.0-8.3
# TVs (glibc 2.24) do not have: SAM cannot exec bin/run (= atlvdec) at all, and a GLIBC_2.34 atlfix32.so in
# LD_PRELOAD is FATAL to the system-loader /bin/sh that runs AppRun (a version failure in a preloaded object kills
# the process; a missing preload file is only a warning). Stretch binds them to GLIBC_2.4 and dlopen/dlsym come
# from libdl.so.2 (NEEDED), as on 2.24. Stretch is EOL: apt sources are archive.debian.org (already the image
# default; the sed is a no-op safeguard), Release expiry is ignored, and the stretch-updates 404 is tolerated
# (update || true; the install below still fails loudly if the main repo is unreachable).
docker run --rm -v "$S":/s:ro -v "$O":/o debian:stretch-slim sh -c '
set -e
sed -i "s|http://deb.debian.org|http://archive.debian.org|g; s|http://security.debian.org|http://archive.debian.org|g" /etc/apt/sources.list
apt-get -o Acquire::Check-Valid-Until=false update -qq >/dev/null 2>&1 || true
apt-get -o Acquire::Check-Valid-Until=false install -y -qq gcc-arm-linux-gnueabi libc6-dev-armel-cross >/dev/null 2>&1
arm-linux-gnueabi-gcc -O2 -Wall -march=armv8-a+crc -marm -c /s/atlvdec/tgvm_crc_arm.c -o /tmp/tgvm_crc_arm.o
arm-linux-gnueabi-gcc -O2 -Wall -static-libgcc -rdynamic -march=armv7-a -mfpu=neon -mfloat-abi=softfp -mthumb -DTGVM_HAVE_ARM_CRC -o /o/atlvdec /s/atlvdec/atlvdec.c /s/atlvdec/sf.c /s/atlvdec/acb.c /s/atlvdec/caps.c /s/atlvdec/ssguard.c /s/atlvdec/tg_vm.c /tmp/tgvm_crc_arm.o -ldl -lpthread
arm-linux-gnueabi-strip /o/atlvdec
echo "glibc symbols needed by atlvdec:"; arm-linux-gnueabi-objdump -T /o/atlvdec | grep -o "GLIBC_[0-9.]*" | sort -uV | tr "\n" " "; echo
arm-linux-gnueabi-gcc -O2 -Wall -march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=softfp -marm -fno-omit-frame-pointer -shared -fPIC \
    -fvisibility=hidden -o /o/atlfix32.so /s/atlfix/atlfix.c -ldl
arm-linux-gnueabi-strip /o/atlfix32.so
echo "glibc symbols needed by atlfix32.so:"; arm-linux-gnueabi-objdump -T /o/atlfix32.so | grep -o "GLIBC_[0-9.]*" | sort -uV | tr "\n" " "; echo
# fail loudly if either helper needs a glibc newer than 2.24 (the oldest TV we support)
for b in atlvdec atlfix32.so; do
  if arm-linux-gnueabi-objdump -T /o/$b | grep -q "GLIBC_2\.\(2[5-9]\|[3-9][0-9]\)"; then echo "$b needs glibc > 2.24" >&2; exit 1; fi
done
chown $(stat -c %u:%g /o) /o/*'
file "$O"/* | sed "s#$O/##"
