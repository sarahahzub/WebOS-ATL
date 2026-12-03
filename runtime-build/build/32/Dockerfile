# 32-bit (armel softfp, armv7) ATL build environment: the deps + jdk stages of Oracle's container atl32-build.
# Build (on an arm64 host that runs AArch32 natively, e.g. GitHub ubuntu-24.04-arm; no QEMU needed):
#   docker build --platform linux/arm/v5 -t atl32-env build/32
# Run every build command in it under `setarch linux32` (uname -m = armv8l, as on Oracle).
# BASE: the debian:trixie-slim index digest atl32-build was created from (2026-10-05); arm/v5 selects armel.
ARG BASE=debian@sha256:a29215f6a35e51e22adffa17f89e9d2ef06214e64a2bad10d765c46aea49f11f
FROM --platform=linux/arm/v5 ${BASE}
ARG SNAPSHOT=20261012T203600Z
COPY env.sh packages.lock /env/
COPY gtk /env/gtk/
RUN SNAPSHOT=${SNAPSHOT} setarch linux32 bash /env/env.sh
# Rebuilt GTK 4.18.6 + composite-node backport (video-hole, plan 3.1): installs
# + holds the 4 debs, verifies gsk_composite_node_new. See gtk/README.md.
RUN SNAPSHOT=${SNAPSHOT} setarch linux32 bash /env/gtk/build-gtk.sh
ENV JAVA_HOME=/opt/jdk8 LC_ALL=C.UTF-8
