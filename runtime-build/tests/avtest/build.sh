#!/bin/sh
# build.sh [OUT]: avtest.apk - what the runtime advertises to players (codecs, profiles, sizes, DRM; "AVPROBE" lines),
# then a flash-and-beep A/V sync clip played through MediaCodec + AudioTrack the way ExoPlayer does ("AVSYNC" lines;
# see SyncPlayer.java). AVTEST=probe in the app's environment: the probe only.
# The clip (1920x1080 at 60 fps, 30 s, H.264 without B-frames, a white frame every 2 s and a moving bar) is made
# with ffmpeg and kept in OUT/avtest-sync.h264.
set -e
OUT=$(cd "${1:-.}" && pwd)
SDK=${ANDROID_SDK:-/opt/android-sdk}
BT=$SDK/build-tools/34.0.0
AJ=$SDK/platforms/android-34/android.jar
H=$(cd "$(dirname "$0")" && pwd)
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
if [ ! -s "$OUT/avtest-sync.h264" ]; then
	ffmpeg -hide_banner -loglevel error -y -f lavfi -i "color=c=black:s=1920x1080:r=60:d=30" \
		-vf "drawbox=x='mod(t*960,1880)':y=0:w=40:h=120:color=0xb4b4b4:t=fill,drawbox=x=0:y=0:w=iw:h=ih:color=white:t=fill:enable='lt(mod(n,120),1)',format=yuv420p" \
		-c:v libx264 -profile:v high -preset veryfast -bf 0 -g 60 -x264-params aud=1:keyint=60 -bsf:v h264_mp4toannexb \
		-f h264 "$OUT/avtest-sync.h264"
fi
# the same beeps (1 kHz, 50 ms, at every flash) as AC-3 and E-AC-3, for AVTEST_ENC=5 / 6 (passthrough tracks): 48 kHz
# stereo at 192 kb/s, every frame 768 bytes and 1536 samples
for c in ac3 eac3; do
	if [ ! -s "$OUT/avtest-beeps.$c" ]; then
		ffmpeg -hide_banner -loglevel error -y -f lavfi -i "aevalsrc='if(lt(mod(t,2),0.05),0.5*sin(2*PI*1000*t),0)|if(lt(mod(t,2),0.05),0.5*sin(2*PI*1000*t),0)':s=48000:d=40" \
			-c:a $c -b:a 192k -f $c "$OUT/avtest-beeps.$c"
	fi
done
# the same clip with the beeps as AAC in an MP4 (AVTEST=videoview / mediaplayer: the framework's player)
if [ ! -s "$OUT/avtest-sync.mp4" ]; then
	ffmpeg -hide_banner -loglevel error -y -r 60 -f h264 -i "$OUT/avtest-sync.h264" -f lavfi \
		-i "aevalsrc='if(lt(mod(t,2),0.05),0.5*sin(2*PI*1000*t),0)|if(lt(mod(t,2),0.05),0.5*sin(2*PI*1000*t),0)':s=48000:d=30" \
		-c:v copy -c:a aac -b:a 128k -t 30 -movflags +faststart "$OUT/avtest-sync.mp4"
fi
# the same with the sound ending at 10 s (AVTEST_CLIP=short: the clock goes on without it)
if [ ! -s "$OUT/avtest-short.mp4" ]; then
	ffmpeg -hide_banner -loglevel error -y -i "$OUT/avtest-sync.mp4" -map 0:v -map 0:a -c copy -t 30 \
		-bsf:a noise=drop='gt(pts*tb\,10)' -movflags +faststart "$OUT/avtest-short.mp4"
fi
mkdir -p "$W/res/values" "$W/classes" "$W/gen" "$W/assets"
cp "$OUT/avtest-sync.h264" "$W/assets/sync.h264"
cp "$OUT/avtest-beeps.ac3" "$W/assets/beeps.ac3"
cp "$OUT/avtest-beeps.eac3" "$W/assets/beeps.eac3"
cp "$OUT/avtest-sync.mp4" "$W/assets/sync.mp4"
cp "$OUT/avtest-short.mp4" "$W/assets/short.mp4"
$BT/aapt2 compile --dir "$W/res" -o "$W/res.zip"
$BT/aapt2 link -o "$W/base.apk" -I "$AJ" --manifest "$H/AndroidManifest.xml" -0 mp4 -A "$W/assets" "$W/res.zip" --java "$W/gen"
javac -source 8 -target 8 -nowarn -bootclasspath "$AJ" -cp "$AJ" -d "$W/classes" $(find "$H/src" "$W/gen" -name '*.java')
$BT/d8 --release --lib "$AJ" --output "$W" $(find "$W/classes" -name '*.class')
cp "$W/base.apk" "$OUT/avtest.apk"
(cd "$W" && zip -q "$OUT/avtest.apk" classes.dex)
echo "$OUT/avtest.apk"
