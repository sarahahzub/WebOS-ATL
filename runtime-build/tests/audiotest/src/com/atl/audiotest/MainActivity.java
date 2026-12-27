package com.atl.audiotest;

import android.app.Activity;
import android.media.*;
import android.os.Bundle;
import java.io.*;
import java.nio.ByteBuffer;
import java.util.concurrent.*;

/* What a music app with crossfade does: several players at once, each with its own thread that decodes, plays, seeks and
 * skips, and the old sound tracks released on yet another thread (as ExoPlayer does). Then the memory many songs leave. */
public class MainActivity extends Activity {
	static final int PLAYERS = 4, RATE = 48000;
	static final ExecutorService releaser = Executors.newSingleThreadExecutor();

	static void track(int rounds) throws Exception {
		byte[] pcm = new byte[RATE / 50 * 4];
		for (int i = 0; i < rounds; i++) {
			final AudioTrack t = new AudioTrack(AudioManager.STREAM_MUSIC, RATE, AudioFormat.CHANNEL_OUT_STEREO,
			                                    AudioFormat.ENCODING_PCM_16BIT, 19200, AudioTrack.MODE_STREAM);
			for (int j = 0; j < 3; j++) {
				t.play();
				for (int k = 0; k < 8; k++) {
					t.write(pcm, 0, pcm.length, AudioTrack.WRITE_NON_BLOCKING);
					t.getPlaybackHeadPosition();
				}
				t.pause();
				t.flush();
			}
			releaser.execute(new Runnable() {
				@Override
				public void run() { t.release(); }
			});
		}
	}

	static void codec(int rounds) throws Exception {
		byte[] head = {'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, 2, 0x38, 1, (byte)0x80, (byte)0xbb, 0, 0, 0, 0, 0};
		byte[] silence = {(byte)0xfc, (byte)0xff, (byte)0xfe}; /* 20 ms, stereo */
		for (int i = 0; i < rounds; i++) {
			MediaFormat f = MediaFormat.createAudioFormat("audio/opus", RATE, 2);
			f.setByteBuffer("csd-0", ByteBuffer.wrap(head));
			MediaCodec c = MediaCodec.createDecoderByType("audio/opus");
			c.configure(f, null, null, 0);
			c.start();
			MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
			int out = 0;
			for (int k = 0; k < 40 && out < 5; k++) {
				int in = c.dequeueInputBuffer(5000);
				if (in >= 0) {
					c.getInputBuffer(in).clear();
					c.getInputBuffer(in).put(silence);
					c.queueInputBuffer(in, 0, silence.length, k * 20000L, 0);
				}
				int o = c.dequeueOutputBuffer(info, 5000);
				if (o >= 0) {
					out++;
					c.releaseOutputBuffer(o, false);
				}
			}
			if (out < 5)
				throw new IllegalStateException("only " + out + " blocks decoded");
			c.release();
		}
	}

	static long rssKb() throws IOException {
		BufferedReader r = new BufferedReader(new FileReader("/proc/self/status"));
		try {
			for (String l; (l = r.readLine()) != null;)
				if (l.startsWith("VmRSS:"))
					return Long.parseLong(l.replaceAll("[^0-9]", ""));
		} finally {
			r.close();
		}
		return 0;
	}

	static void together(String name, final boolean tracks, final boolean codecs, final int rounds) throws Exception {
		System.out.println("AT start " + name);
		ExecutorService pool = Executors.newFixedThreadPool(PLAYERS * 2);
		java.util.List<Future<?>> all = new java.util.ArrayList<Future<?>>();
		for (int i = 0; i < PLAYERS; i++) {
			if (tracks)
				all.add(pool.submit(new Callable<Object>() {
					@Override
					public Object call() throws Exception { track(rounds); return null; }
				}));
			if (codecs)
				all.add(pool.submit(new Callable<Object>() {
					@Override
					public Object call() throws Exception { codec(rounds); return null; }
				}));
		}
		for (Future<?> f : all)
			f.get();
		pool.shutdown();
		System.out.println("AT ok " + name);
	}

	@Override
	protected void onCreate(Bundle b) {
		super.onCreate(b);
		new Thread() {
			@Override
			public void run() {
				try {
					/* the heaps grow to their working size first: only what still grows in the last batch is lost */
					long kb = 0;
					for (int batch = 0; batch < 4; batch++) {
						System.gc();
						long before = rssKb();
						codec(300);
						System.gc();
						kb = (rssKb() - before) / 300;
						System.out.println("AT memory kept per decoder: " + kb + " KB");
					}
					System.out.println("AT " + (kb < 4 ? "ok" : "FAIL") + " memory");
					together("decoders", false, true, 60);
					together("tracks", true, false, 60);
					together("both", true, true, 60);
				} catch (Throwable t) {
					t.printStackTrace();
					System.out.println("AT FAIL " + t);
				}
				System.out.println("AT END");
			}
		}.start();
	}
}
