#!/bin/bash
# env.sh: recreates the 32-bit (armel softfp) build environment of Oracle's container `atl32-build`. Run by the
# Dockerfile under `setarch linux32`, on debian:trixie-slim linux/arm/v5 (the same base image digest).
# It is the `deps` and `jdk` stages of Oracle ~/atl/armhf/build-in-container.sh (copy in oracle/), plus the one package
# that was added by hand later (libasound2-plugins, 2026-10-30), from the Debian snapshot of the day the deps stage ran
# (2026-10-12 20:36 UTC). Afterwards every package of packages.lock (dpkg-query of atl32-build) is forced to its
# locked version, and the remaining difference is written to /etc/atl32-env.diff (empty = identical package set).
set -euo pipefail
SNAPSHOT=${SNAPSHOT:-20261012T203600Z}
export DEBIAN_FRONTEND=noninteractive LC_ALL=C.UTF-8
log() { echo "[env $(date -u +%T)] $*"; }

cat > /etc/apt/sources.list.d/debian.sources <<EOF
Types: deb
URIs: http://snapshot.debian.org/archive/debian/$SNAPSHOT
Suites: trixie trixie-updates
Components: main
Signed-By: /usr/share/keyrings/debian-archive-keyring.pgp

Types: deb
URIs: http://snapshot.debian.org/archive/debian-security/$SNAPSHOT
Suites: trixie-security
Components: main
Signed-By: /usr/share/keyrings/debian-archive-keyring.pgp
EOF
cat > /etc/apt/apt.conf.d/80atl32 <<'EOF'
Acquire::Check-Valid-Until "false";
Acquire::Retries "5";
Acquire::http::Timeout "60";
APT::Install-Recommends "false";
EOF

# ---- stage_deps (verbatim package lists) ----
req="build-essential git meson ninja-build pkg-config cmake python3 python-is-python3 zip unzip curl
ca-certificates autoconf automake libtool patchelf squashfs-tools file util-linux
libasound2-dev libavcodec-dev libswscale-dev libcap-dev libdrm-dev libglib2.0-dev libglib2.0-bin
libgtk-4-dev libgudev-1.0-dev libopenxr-dev libportal-dev libsqlite3-dev libwebkitgtk-6.0-dev
libsecret-1-dev libvulkan-dev libegl-dev libgles-dev libgl-dev libwayland-dev wayland-protocols
libbsd-dev libunwind-dev libelf-dev libicu-dev libssl-dev libexpat1-dev liblz4-dev liblzma-dev
libpng-dev zlib1g-dev libfontconfig-dev libselinux1-dev libwebp-dev
libegl-mesa0 libgl1-mesa-dri mesa-libgallium libgbm1 libwayland-egl1 fonts-dejavu-core gstreamer1.0-libav"
opt="librsvg2-common-free librsvg2-common libgtk4-layer-shell-dev libsdl2-dev libsndfile1-dev
libpipewire-0.3-dev libgraphene-1.0-dev libxkbcommon-dev glslang-tools"
have=() miss=()
dpkg --add-architecture armhf
apt-get update
for p in $req; do
	if apt-cache show "$p" >/dev/null 2>&1; then have+=("$p"); else miss+=("$p"); fi
done
[ ${#miss[@]} -eq 0 ] || log "WARNING: required packages not in archive: ${miss[*]}"
apt-get install -y --no-install-recommends "${have[@]}"
for p in $opt; do
	apt-get install -y --no-install-recommends "$p" || log "optional package skipped: $p"
done
apt-get install -y --no-install-recommends libc6:armhf zlib1g:armhf
rm -rf /tmp/vg && mkdir -p /tmp/vg && cd /tmp/vg
apt-get download valgrind:armhf
dpkg -x valgrind_*.deb root
cp -r root/usr/include/valgrind /usr/include/
test -f /usr/include/valgrind/valgrind.h
cd / && rm -rf /tmp/vg
# ---- stage_jdk: Temurin 8 arm32, pinned to the build installed in atl32-build (1.8.0_504-b01) ----
apt-get install -y --no-install-recommends libc6:armhf zlib1g:armhf libatomic1:armhf libstdc++6:armhf
# added by hand on Oracle on 2026-10-30 (apt history of atl32-build)
apt-get install -y --no-install-recommends libasound2-plugins
JDK_URL=https://github.com/adoptium/temurin8-binaries/releases/download/jdk8u504-b01/OpenJDK8U-jdk_arm_linux_hotspot_8u504b01.tar.gz
JDK_SHA=b3e720d6515ec36b7de8a885e7e59a9b41968038644167aaff9c88d98b5e2aa7
rm -rf /opt/jdk8 && mkdir -p /opt/jdk8
curl -fL --retry 5 -o /tmp/jdk8.tgz "$JDK_URL"
echo "$JDK_SHA  /tmp/jdk8.tgz" | sha256sum -c -
tar -xzf /tmp/jdk8.tgz -C /opt/jdk8 --strip-components=1
rm -f /tmp/jdk8.tgz
/opt/jdk8/bin/java -version

# ---- force the locked versions, then record what still differs ----
lockdiff() {
	dpkg-query -W -f '${Package}:${Architecture}=${Version}\n' |
		sed -E 's/:(armel|all)=/=/' | LC_ALL=C sort > /tmp/have.lock
	LC_ALL=C sort /env/packages.lock > /tmp/want.lock
	diff /tmp/want.lock /tmp/have.lock || true
}
want=$(lockdiff | sed -n 's/^< //p' | tr '\n' ' ')
if [ -n "$want" ]; then
	log "pinning to packages.lock: $want"
	apt-get install -y --no-install-recommends --allow-downgrades $want || log "WARNING: some locked versions not installable"
fi
lockdiff > /etc/atl32-env.diff
log "package set vs atl32-build: $(grep -c '^[<>]' /etc/atl32-env.diff || true) differing lines (/etc/atl32-env.diff)"
cat /etc/atl32-env.diff
apt-get clean
rm -rf /var/lib/apt/lists/*
dpkg --print-architecture
uname -m
