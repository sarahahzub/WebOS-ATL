#!/bin/bash
# build-in-container.sh SRC_TARBALL OUT: FFmpeg's libraries for the runtime, inside the Debian trixie armel build
# container (runtime-build/build/32/Dockerfile) under `setarch linux32`. Two builds of the same source:
#   - decoders: libavcodec, libavutil, libswscale, libswresample. No encoders, no filters, no external libraries but
#     dav1d (AV1), zlib, bzip2 and lzma: Debian's build links some 50 encoder and filter libraries instead. All audio
#     decoders, which ATL opens by name, and the video decoders of its MediaCodecList with their older relatives.
#   - libavformat with only the demuxers and protocols players use (MP4/MOV, Matroska/WebM, MPEG-TS/PS, HLS, MP3, AAC,
#     Ogg, FLAC, WAV, AC-3, DTS, AVI, FLV, raw H.264/HEVC, subtitles; file and http(s) through GnuTLS). It uses the
#     libavcodec/libavutil of the first build, whose exports cover all it imports.
# OUT/lib: the stripped libraries under their sonames' file names; OUT/include/libavformat: its public headers;
# OUT/BUILDINFO: release, compiler and the configure lines.
set -euo pipefail
SRC=$1; OUT=$2
. "$(dirname "$0")/ffmpeg.env"
J=${JOBS:-$(nproc)}
W=/tmp/ffmpeg-build
rm -rf "$W" "$OUT" && mkdir -p "$W" "$OUT/lib" "$OUT/include"
# the image has no apt lists (env.sh removes them): the two -dev packages come from the image's Debian snapshot
missing=
for p in libdav1d-dev libgnutls28-dev; do dpkg -s "$p" >/dev/null 2>&1 || missing="$missing $p"; done
if [ -n "$missing" ]; then
	apt-get update -qq
	DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends $missing >/dev/null
fi
# Debian's armel compiler targets ARMv5 with floating point in software; the runtime needs ARMv7 with NEON anyway
COMMON="--prefix=/usr --libdir=/usr/lib --arch=arm --cpu=armv7-a --target-os=linux --extra-version=atl \
  --enable-shared --disable-static --enable-pic --disable-programs --disable-doc --disable-autodetect \
  --enable-iconv --enable-zlib --enable-bzlib --enable-lzma \
  --disable-encoders --disable-muxers --disable-avdevice --disable-postproc --disable-devices \
  --disable-hwaccels --disable-indevs --disable-outdevs"
FLAGS=(--extra-cflags="-O2 -march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=softfp -fstack-protector-strong -D_FORTIFY_SOURCE=2" --extra-ldflags="-Wl,-z,relro -Wl,-z,now")
FMT="--enable-gnutls --disable-avfilter --disable-demuxers --disable-protocols \
  --enable-demuxer=mov,matroska,mpegts,hls,mp3,aac,ogg,flac,wav,ac3,eac3,h264,hevc,mpegps,mpegvideo,avi,flv,srt,webvtt,ass,dts,truehd,loas \
  --enable-protocol=file,pipe,fd,http,https,tls,tcp,hls,crypto,data,httpproxy"

build() { # name options...
	local n=$1; shift
	mkdir -p "$W/$n" && tar xJf "$SRC" -C "$W/$n" --strip-components=1
	(cd "$W/$n" && ./configure $COMMON "${FLAGS[@]}" "$@" > "$W/$n.configure.log" 2>&1) || { tail -30 "$W/$n.configure.log"; exit 1; }
	make -C "$W/$n" -j"$J" > "$W/$n.make.log" 2>&1 || { tail -30 "$W/$n.make.log"; exit 1; }
	make -C "$W/$n" install DESTDIR="$W/$n-inst" > "$W/$n.install.log" 2>&1
	echo "$n: ./configure $COMMON ${FLAGS[*]} $*" | tr -s ' ' >> "$OUT/BUILDINFO"
}
echo "FFmpeg $FFMPEG_VERSION ($FFMPEG_URL, sha256 $FFMPEG_SHA256), $(gcc --version | head -1)" > "$OUT/BUILDINFO"
audio=$(tar xJOf "$SRC" --wildcards '*/libavcodec/allcodecs.c' | sed -n '/^\/\* audio codecs \*\//,/^\/\* subtitles \*\//s/^extern const FFCodec ff_\([a-z0-9_]*\)_decoder;.*/\1/p' | paste -sd,)
[ "$(echo "$audio" | tr , '\n' | grep -cxE 'aac|ac3|eac3|dca|truehd|mp3|flac|opus|vorbis|alac|pcm_s16le|adpcm_ms')" = 12 ] ||
	{ echo "ffmpeg: audio decoders not found in allcodecs.c" >&2; exit 1; }
build dec --enable-libdav1d --disable-decoders --enable-decoder="$audio,h264,hevc,vp8,vp9,mpeg2video,libdav1d,mpeg1video,mpegvideo,mpeg4,h263"
build fmt $FMT
for l in libavcodec libavutil libswscale libswresample; do
	f=$(cd "$W/dec-inst/usr/lib" && ls $l.so.*.*.*)
	install -m 644 "$W/dec-inst/usr/lib/$f" "$OUT/lib/$f"
done
f=$(cd "$W/fmt-inst/usr/lib" && ls libavformat.so.*.*.*)
install -m 644 "$W/fmt-inst/usr/lib/$f" "$OUT/lib/$f"
strip --strip-unneeded "$OUT"/lib/*.so.*
cp -r "$W/fmt-inst/usr/include/libavformat" "$OUT/include/"
ls -la "$OUT/lib"
rm -rf "$W"
