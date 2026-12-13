package com.atl.avtest;

import android.app.Activity;
import android.content.res.AssetFileDescriptor;
import android.media.MediaPlayer;
import android.os.Handler;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.widget.VideoView;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;

/* AVTEST=videoview / mediaplayer: the sync clip with AAC beeps in an MP4 (assets/sync.mp4) played through the
 * framework's player, as apps play intro videos and simple clips: VideoView.setVideoPath (a file) or MediaPlayer from
 * the asset's file descriptor onto a SurfaceView. Logs
 *   AVPLAY prepared <w>x<h> <duration ms> | AVPLAY pos <wall s>: <position ms> | AVPLAY seek done at <ms>
 *   AVPLAY completed at <wall ms> | AVPLAY error <what> <extra>
 * The position should follow the wall clock; it pauses AVTEST_PAUSE_MS (default 1000) at 3 s and at AVTEST_SEEK_AT s
 * (default 6) seeks to AVTEST_SEEK_TO ms (default 20000). AVTEST_CLIP=short: assets/short.mp4, whose sound ends at
 * 10 s. AVTEST_URL=<http(s) URL> (VideoView only): that stream instead of the clip. (No anonymous classes: d8 8.2 fails on the MethodParameters
 * javac 21 gives their constructors.) */
final class PlayerTest implements MediaPlayer.OnErrorListener, MediaPlayer.OnCompletionListener, MediaPlayer.OnPreparedListener,
                                  MediaPlayer.OnSeekCompleteListener, SurfaceHolder.Callback {
	private final Activity a;
	private final Handler h = new Handler();
	private MediaPlayer mp;
	private VideoView vv;
	private long t0;
	private boolean seeked, paused;
	private final int seekAt = env("AVTEST_SEEK_AT", 6), seekTo = env("AVTEST_SEEK_TO", 20000), pauseMs = env("AVTEST_PAUSE_MS", 1000);
	private final String clip = "short".equals(System.getenv("AVTEST_CLIP")) ? "short.mp4" : "sync.mp4";
	private final Task tick = new Task(this, 0), resume = new Task(this, 1);

	private static final class Task implements Runnable {
		private final PlayerTest t;
		private final int kind;

		Task(PlayerTest t, int kind) {
			this.t = t;
			this.kind = kind;
		}

		public void run() {
			if (kind == 0)
				t.tick();
			else
				t.resume();
		}
	}

	PlayerTest(Activity a) {
		this.a = a;
	}

	private static int env(String k, int d) {
		String v = System.getenv(k);
		return v != null ? Integer.parseInt(v) : d;
	}

	private String copyAsset() throws Exception {
		File f = new File(a.getCacheDir(), clip);
		InputStream in = a.getAssets().open(clip);
		FileOutputStream out = new FileOutputStream(f);
		byte[] b = new byte[65536];
		for (int n; (n = in.read(b)) > 0;)
			out.write(b, 0, n);
		out.close();
		in.close();
		return f.getPath();
	}

	public boolean onError(MediaPlayer m, int what, int extra) {
		System.out.println("AVPLAY error " + what + " " + extra);
		return true;
	}

	public void onCompletion(MediaPlayer m) {
		System.out.println("AVPLAY completed at " + (System.nanoTime() - t0) / 1000000 + " ms");
	}

	public void onSeekComplete(MediaPlayer x) {
		System.out.println("AVPLAY seek done at " + x.getCurrentPosition() + " ms");
	}

	public void onPrepared(MediaPlayer m) {
		System.out.println("AVPLAY prepared " + m.getVideoWidth() + "x" + m.getVideoHeight() + " " + m.getDuration() + " ms (" +
		                   (vv != null ? "VideoView" : "MediaPlayer") + ")");
		m.setOnSeekCompleteListener(this);
		if (vv == null)
			m.start();
		t0 = System.nanoTime();
		h.postDelayed(tick, 500);
	}

	void startVideoView() throws Exception {
		vv = new VideoView(a);
		a.setContentView(vv);
		vv.setOnErrorListener(this);
		vv.setOnCompletionListener(this);
		vv.setOnPreparedListener(this);
		String url = System.getenv("AVTEST_URL");
		if (url != null)
			vv.setVideoURI(android.net.Uri.parse(url));
		else
			vv.setVideoPath(copyAsset());
		vv.start();
	}

	void startMediaPlayer() {
		SurfaceView sv = new SurfaceView(a);
		a.setContentView(sv);
		sv.getHolder().addCallback(this);
	}

	public void surfaceCreated(SurfaceHolder holder) {
		try {
			mp = new MediaPlayer();
			AssetFileDescriptor afd = a.getAssets().openFd(clip);
			mp.setDataSource(afd.getFileDescriptor(), afd.getStartOffset(), afd.getLength());
			afd.close();
			mp.setDisplay(holder);
			mp.setOnErrorListener(this);
			mp.setOnCompletionListener(this);
			mp.setOnPreparedListener(this);
			mp.prepareAsync();
		} catch (Exception e) {
			System.out.println("AVPLAY failed: " + e);
		}
	}

	public void surfaceChanged(SurfaceHolder holder, int f, int w, int hh) {}

	public void surfaceDestroyed(SurfaceHolder holder) {
		if (mp != null)
			mp.release();
		mp = null;
	}

	private int position() {
		return vv != null ? vv.getCurrentPosition() : mp != null ? mp.getCurrentPosition() : -1;
	}

	private void resume() {
		System.out.println("AVPLAY resume at " + position() + " ms");
		if (vv != null)
			vv.start();
		else if (mp != null)
			mp.start();
	}

	private void tick() {
		long wall = (System.nanoTime() - t0) / 1000000;
		int p = position();
		System.out.println(String.format("AVPLAY pos %.1f s: %d ms", wall / 1000.0, p));
		if (!paused && wall >= 3000 && pauseMs > 0) {
			paused = true;
			if (vv != null)
				vv.pause();
			else if (mp != null)
				mp.pause();
			System.out.println("AVPLAY pause at " + p + " ms");
			h.postDelayed(resume, pauseMs);
		}
		if (!seeked && wall >= seekAt * 1000L && seekTo >= 0) {
			seeked = true;
			System.out.println("AVPLAY seek to " + seekTo + " ms");
			if (vv != null)
				vv.seekTo(seekTo);
			else if (mp != null)
				mp.seekTo(seekTo);
		}
		h.postDelayed(tick, 500);
	}

	void stop() {
		h.removeCallbacksAndMessages(null);
		if (mp != null)
			mp.release();
		mp = null;
		if (vv != null)
			vv.stopPlayback();
	}
}
