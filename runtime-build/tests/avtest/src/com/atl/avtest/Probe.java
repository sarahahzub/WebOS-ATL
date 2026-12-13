package com.atl.avtest;

import android.media.MediaCodecInfo;
import android.media.MediaCodecList;
import android.media.MediaDrm;
import java.util.UUID;

/* What the runtime advertises to players: one line per decoder ("AVPROBE codec ..."), and DRM ("AVPROBE drm ..").
 * Lines are stable so a harness can grep them. */
final class Probe {
	static void run(android.content.Context ctx) {
		MediaCodecInfo[] infos = new MediaCodecList(MediaCodecList.REGULAR_CODECS).getCodecInfos();
		for (MediaCodecInfo i : infos) {
			if (i == null)
				continue;
			for (String t : i.getSupportedTypes()) {
				StringBuilder b = new StringBuilder("AVPROBE codec " + t + " name=" + i.getName() + " hw=" + i.isHardwareAccelerated());
				MediaCodecInfo.CodecCapabilities c = i.getCapabilitiesForType(t);
				b.append(" profiles=");
				for (MediaCodecInfo.CodecProfileLevel pl : c.profileLevels)
					b.append(String.format("%x/%x,", pl.profile, pl.level));
				MediaCodecInfo.VideoCapabilities v = c.getVideoCapabilities();
				if (v != null)
					b.append(" max=" + v.getSupportedWidths().getUpper() + "x" + v.getSupportedHeights().getUpper() +
					         " 2160p=" + v.isSizeSupported(3840, 2160) + " 1080p=" + v.isSizeSupported(1920, 1080));
				System.out.println(b);
			}
		}
		UUID wv = UUID.fromString("edef8ba9-79d6-4ace-a3c8-27dcd51d21ed");
		String made;
		try {
			new MediaDrm(wv).close();
			made = "yes";
		} catch (Exception e) {
			made = "no (" + e.getClass().getSimpleName() + ")";
		}
		System.out.println("AVPROBE drm widevine supported=" + MediaDrm.isCryptoSchemeSupported(wv) + " constructed=" + made);
		/* passthrough, as ExoPlayer reads it: AudioTrack.isDirectPlaybackSupported (Android 10+) and the sticky
		 * HDMI_AUDIO_PLUG broadcast (before 10) */
		StringBuilder pt = new StringBuilder("AVPROBE passthrough");
		for (int e : new int[] {5, 6}) {
			boolean ok = false;
			try {
				ok = (Boolean)android.media.AudioTrack.class.getMethod("isDirectPlaybackSupported", android.media.AudioFormat.class,
				                                                        android.media.AudioAttributes.class)
				         .invoke(null, new android.media.AudioFormat.Builder().setEncoding(e).setSampleRate(48000)
				                           .setChannelMask(android.media.AudioFormat.CHANNEL_OUT_STEREO).build(),
				                 new android.media.AudioAttributes.Builder().build());
			} catch (Exception x) {
				pt.append(" (").append(x.getClass().getSimpleName()).append(")");
			}
			pt.append(e == 5 ? " ac3=" : " eac3=").append(ok);
		}
		android.content.Intent plug = ctx.registerReceiver(null, new android.content.IntentFilter("android.media.action.HDMI_AUDIO_PLUG"));
		int[] encs = plug == null ? null : plug.getIntArrayExtra("android.media.extra.ENCODINGS");
		pt.append(" hdmi_plug=").append(plug == null ? "none" : java.util.Arrays.toString(encs) + " max_ch=" +
		                                                     plug.getIntExtra("android.media.extra.MAX_CHANNEL_COUNT", 0));
		System.out.println(pt);
		System.out.println("AVPROBE done");
	}
}
