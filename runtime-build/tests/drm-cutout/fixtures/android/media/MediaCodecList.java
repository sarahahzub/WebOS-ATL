package android.media;

/* Host fixture: tests choose whether a codec name is audio. */
public final class MediaCodecList {
	static boolean audioDecoder;

	private MediaCodecList() {}

	static boolean isAudioDecoder(String name) {
		return audioDecoder;
	}
}
