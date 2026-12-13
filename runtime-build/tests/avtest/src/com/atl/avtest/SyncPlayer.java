package com.atl.avtest;

import android.content.res.AssetManager;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioTimestamp;
import android.media.AudioTrack;
import android.media.MediaCodec;
import android.media.MediaFormat;
import android.view.Surface;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.List;

/* The flash-and-beep sync test, played the way ExoPlayer plays (non-tunneled): H.264 through MediaCodec onto a
 * SurfaceView, PCM through an AudioTrack, and each video frame released for the time the AudioTrack's clock says
 * it is due (releaseOutputBuffer(index, releaseTimeNs); frames more than 30 ms late are dropped, as ExoPlayer does).
 *
 * The clip (assets/sync.h264, 1920x1080 at 60 fps, no B-frames) is black with a white frame every 2 s and a bar that
 * moves 16 px per frame; the sound is silence with a 1 kHz beep of 50 ms starting on the same instant as each white
 * frame. A phone filming the TV (tools/avsync_analyze.py) measures what is seen against what is heard.
 *
 * The app also logs its own view, once per flash:
 *   AVSYNC flash <n> pts <s> video due <ms> audio heard <ms> offset <ms>
 * "video due" is the time the frame was released for, "audio heard" when the AudioTrack's timestamps say the beep's
 * first sample plays, both on System.nanoTime; offset = video - audio (positive: picture after the sound). That is the
 * runtime's own account (its AudioTrack clock), not what reaches the eye and ear. Every 10 s:
 *   AVSYNC stats <s> s: released <n> dropped <n> late <n>, offset avg <ms> max <ms>
 * Env (the app's settings: ENV_AVTEST_...): AVTEST_SECONDS (0 = until Back), AVTEST_BEEP_MS (50),
 * AVTEST_TRACK_FIRST (0; 1: the AudioTrack is made and filled before the video decoder, as ExoPlayer does),
 * AVTEST_ENC (1 PCM; 5 AC-3, 6 E-AC-3: the same beeps from assets/beeps.ac3 / .eac3 through a passthrough track, as
 * ExoPlayer writes Dolby audio to a TV that takes it). */
final class SyncPlayer implements Runnable {
	private static final int RATE = 48000;
	private static final long FRAME_US = 1000000L / 60;
	private static final long FLASH_EVERY_US = 2000000L;

	private final AssetManager assets;
	private final Surface surface;
	private volatile boolean stop;
	private Thread thread;

	SyncPlayer(AssetManager assets, Surface surface) {
		this.assets = assets;
		this.surface = surface;
	}

	void start() {
		thread = new Thread(this, "avtest-sync");
		thread.start();
	}

	void stop() {
		stop = true;
		if (thread != null)
			try {
				thread.join(3000);
			} catch (InterruptedException e) {
			}
	}

	private static long env(String n, long d) {
		String v = System.getenv(n);
		try {
			return v == null || v.isEmpty() ? d : Long.parseLong(v);
		} catch (NumberFormatException e) {
			return d;
		}
	}

	/* access units of an Annex-B stream with access unit delimiters (x264 aud=1) */
	private static List<byte[]> accessUnits(byte[] s) {
		List<Integer> starts = new ArrayList<Integer>();
		for (int i = 0; i + 4 < s.length; i++)
			if (s[i] == 0 && s[i + 1] == 0 && ((s[i + 2] == 1 && (s[i + 3] & 0x1f) == 9) ||
			                                  (s[i + 2] == 0 && s[i + 3] == 1 && (s[i + 4] & 0x1f) == 9)))
				if (starts.isEmpty() || i > starts.get(starts.size() - 1) + 3)
					starts.add(i);
		List<byte[]> aus = new ArrayList<byte[]>();
		for (int k = 0; k < starts.size(); k++) {
			int a = starts.get(k), b = k + 1 < starts.size() ? starts.get(k + 1) : s.length;
			byte[] au = new byte[b - a];
			System.arraycopy(s, a, au, 0, au.length);
			aus.add(au);
		}
		return aus;
	}

	private static byte[] readAll(InputStream in) throws Exception {
		ByteArrayOutputStream o = new ByteArrayOutputStream();
		byte[] b = new byte[65536];
		int n;
		while ((n = in.read(b)) > 0)
			o.write(b, 0, n);
		in.close();
		return o.toByteArray();
	}

	/* the audio clock (us of content) and the time it was read, from AudioTrack timestamps as ExoPlayer reads them */
	private final AudioTimestamp ts = new AudioTimestamp();

	private long audioUs(AudioTrack t, long now) {
		if (t.getTimestamp(ts) && ts.framePosition > 0)
			return ts.framePosition * 1000000L / RATE + (now - ts.nanoTime) / 1000;
		return t.getPlaybackHeadPosition() * 1000000L / RATE;
	}

	/* 10 ms of the clip's sound from frame `from`: a 1 kHz beep at each flash */
	private static void fill(short[] pcm, long from, long beepUs) {
		for (int i = 0; i < pcm.length / 2; i++) {
			long tUs = (from + i) * 1000000L / RATE;
			boolean beep = tUs % FLASH_EVERY_US < beepUs;
			short v = beep ? (short)(Math.sin(2 * Math.PI * 1000 * tUs / 1e6) * 12000) : 0;
			pcm[2 * i] = pcm[2 * i + 1] = v;
		}
	}

	@Override
	public void run() {
		MediaCodec codec = null;
		AudioTrack track = null;
		try {
			List<byte[]> aus = accessUnits(readAll(assets.open("sync.h264")));
			long clipUs = aus.size() * FRAME_US, seconds = env("AVTEST_SECONDS", 0), beepUs = env("AVTEST_BEEP_MS", 50) * 1000;
			System.out.println("AVSYNC clip " + aus.size() + " frames (" + clipUs / 1000 + " ms), 1920x1080 at 60 fps; " +
			                   (seconds > 0 ? seconds + " s" : "until Back"));
			MediaFormat f = MediaFormat.createVideoFormat("video/avc", 1920, 1080);
			f.setInteger(MediaFormat.KEY_FRAME_RATE, 60);
			/* AVTEST_TRACK_FIRST=1: as ExoPlayer, the AudioTrack is made and filled before the video decoder, and play() comes
			 * after it (ATL's Mode B holds such a track until the video is open) */
			boolean trackFirst = env("AVTEST_TRACK_FIRST", 0) != 0;
			if (!trackFirst) {
				codec = MediaCodec.createDecoderByType("video/avc");
				codec.configure(f, surface, null, 0);
				codec.start();
			}
			int enc = (int)env("AVTEST_ENC", 1);
			byte[] dolby = enc == 5 || enc == 6 ? readAll(assets.open(enc == 5 ? "beeps.ac3" : "beeps.eac3")) : null;
			final int DFRAME = 768; /* bytes of one frame of the clips (192 kb/s), 1536 samples */
			long dolbyFrame = 0;
			if (dolby != null)
				System.out.println("AVSYNC audio: " + (enc == 5 ? "AC-3" : "E-AC-3") + " passthrough track, " + dolby.length / DFRAME + " frames");
			int minBuf = AudioTrack.getMinBufferSize(RATE, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT);
			track = new AudioTrack.Builder()
			            .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
			                                    .setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build())
			            .setAudioFormat(new AudioFormat.Builder().setSampleRate(RATE).setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
			                                .setEncoding(dolby != null ? enc : AudioFormat.ENCODING_PCM_16BIT).build())
			            .setBufferSizeInBytes(Math.max(minBuf, RATE * 4 / 2)).setTransferMode(AudioTrack.MODE_STREAM).build();

			MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
			ArrayDeque<long[]> out = new ArrayDeque<long[]>(); /* {index, pts} decoded, not yet released */
			short[] pcm = new short[RATE / 100 * 2];             /* 10 ms of stereo */
			long audioFrames = 0;                                 /* written so far */
			if (trackFirst) {
				for (int k = 0; dolby != null && k < 7; k++) { /* 224 ms of Dolby frames */
					int at = (int)(dolbyFrame++ % (dolby.length / DFRAME)) * DFRAME;
					if (track.write(ByteBuffer.wrap(dolby, at, DFRAME), DFRAME, AudioTrack.WRITE_NON_BLOCKING) != DFRAME)
						throw new IllegalStateException("prefill write fell short");
					audioFrames += 1536;
				}
				for (int k = 0; dolby == null && k < 20; k++) { /* 200 ms, the first 200 ms of the clip's sound */
					fill(pcm, audioFrames, beepUs);
					ByteBuffer b = ByteBuffer.allocate(pcm.length * 2).order(java.nio.ByteOrder.LITTLE_ENDIAN);
					b.asShortBuffer().put(pcm);
					if (track.write(b, b.remaining(), AudioTrack.WRITE_NON_BLOCKING) != pcm.length * 2)
						throw new IllegalStateException("prefill write fell short");
					audioFrames += pcm.length / 2;
				}
				System.out.println("AVSYNC track made and 200 ms written before the video decoder");
				codec = MediaCodec.createDecoderByType("video/avc");
				codec.configure(f, surface, null, 0);
				codec.start();
			}
			track.play();
			int inIdx = 0;
			long start = System.nanoTime();
			long released = 0, dropped = 0, late = 0, offSum = 0, offMax = 0, offN = 0, lastStats = start;
			long[] dueOfFlash = new long[4096];
			ByteBuffer pending = null;
			while (!stop) {
				long now = System.nanoTime();
				if (seconds > 0 && now - start > seconds * 1000000000L)
					break;
				/* audio: keep ~300 ms queued, written without blocking (ExoPlayer's WRITE_NON_BLOCKING) */
				while (dolby != null && audioFrames * 1000000L / RATE - audioUs(track, now) < 300000) {
					int at = (int)(dolbyFrame % (dolby.length / DFRAME)) * DFRAME;
					if (track.write(ByteBuffer.wrap(dolby, at, DFRAME), DFRAME, AudioTrack.WRITE_NON_BLOCKING) != DFRAME)
						break;
					dolbyFrame++;
					audioFrames += 1536;
				}
				while (dolby == null && audioFrames * 1000000L / RATE - audioUs(track, now) < 300000) {
					if (pending == null) {
						fill(pcm, audioFrames, beepUs);
						pending = ByteBuffer.allocate(pcm.length * 2).order(java.nio.ByteOrder.LITTLE_ENDIAN);
						pending.asShortBuffer().put(pcm);
					}
					int n = track.write(pending, pending.remaining(), AudioTrack.WRITE_NON_BLOCKING);
					if (n <= 0)
						break;
					if (pending.remaining() == 0) {
						audioFrames += pcm.length / 2;
						pending = null;
					}
				}
				/* video input */
				int in;
				while ((in = codec.dequeueInputBuffer(0)) >= 0) {
					byte[] au = aus.get(inIdx % aus.size());
					ByteBuffer b = codec.getInputBuffer(in);
					b.clear();
					b.put(au);
					codec.queueInputBuffer(in, 0, au.length, inIdx * 1000000L / 60, 0); /* exact: 120 frames = 2 s */
					inIdx++;
				}
				/* video output */
				int o;
				while ((o = codec.dequeueOutputBuffer(info, 0)) >= 0)
					out.add(new long[] {o, info.presentationTimeUs});
				while (!out.isEmpty()) {
					long[] h = out.peek();
					long pos = audioUs(track, now);
					if (pos <= 0)
						break; /* the sound has not started: hold the first frame */
					long early = h[1] - pos;
					if (early < -30000) {
						codec.releaseOutputBuffer((int)h[0], false);
						dropped++;
						late++;
						out.poll();
						continue;
					}
					if (early > 50000)
						break;
					long due = now + early * 1000;
					codec.releaseOutputBuffer((int)h[0], due);
					released++;
					long idx = (h[1] * 60 + 500000) / 1000000L;
					if (idx % 120 == 0) {
						int k = (int)(idx / 120);
						if (k < dueOfFlash.length)
							dueOfFlash[k] = due;
					}
					out.poll();
				}
				/* the beep of flash k: when its first sample plays, by the AudioTrack's timestamp */
				if (track.getTimestamp(ts) && ts.framePosition > 0) {
					long k = (ts.framePosition * 1000000L / RATE) / FLASH_EVERY_US;
					long beepFrame = k * FLASH_EVERY_US * RATE / 1000000L;
					if (k > 0 && k < dueOfFlash.length && dueOfFlash[(int)k] != 0 && ts.framePosition - beepFrame < RATE / 5) {
						long heard = ts.nanoTime + (beepFrame - ts.framePosition) * 1000000000L / RATE;
						long off = (dueOfFlash[(int)k] - heard) / 1000;
						System.out.println(String.format("AVSYNC flash %d pts %.3f video due %.1f audio heard %.1f offset %+.1f ms", k,
						                                 k * FLASH_EVERY_US / 1e6, dueOfFlash[(int)k] / 1e6, heard / 1e6, off / 1000.0));
						offSum += Math.abs(off);
						offMax = Math.max(offMax, Math.abs(off));
						offN++;
						dueOfFlash[(int)k] = 0;
					}
				}
				if (now - lastStats > 10000000000L) {
					System.out.println(String.format("AVSYNC stats %.0f s: released %d dropped %d late %d, offset avg %.1f max %.1f ms",
					                                 (now - start) / 1e9, released, dropped, late, offN > 0 ? offSum / 1000.0 / offN : 0.0,
					                                 offMax / 1000.0));
					lastStats = now;
					released = dropped = late = offSum = offMax = offN = 0;
				}
				Thread.sleep(5);
			}
			System.out.println("AVSYNC done");
		} catch (Throwable e) {
			System.out.println("AVSYNC failed: " + e);
			e.printStackTrace();
		} finally {
			if (codec != null)
				try {
					codec.stop();
					codec.release();
				} catch (Throwable e) {
				}
			if (track != null)
				try {
					track.stop();
					track.release();
				} catch (Throwable e) {
				}
		}
	}
}
