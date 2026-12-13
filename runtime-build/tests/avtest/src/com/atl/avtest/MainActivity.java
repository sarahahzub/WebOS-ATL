package com.atl.avtest;

import android.app.Activity;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;

/* avtest. Default: prints what the runtime advertises (Probe), then plays the flash-and-beep sync test (SyncPlayer)
 * until Back. AVTEST=probe: only the probe, then it exits. AVTEST=videoview / mediaplayer: the clip in an MP4 through
 * VideoView / MediaPlayer (PlayerTest). */
public class MainActivity extends Activity implements SurfaceHolder.Callback {
	private SyncPlayer player;
	private PlayerTest ptest;

	@Override
	protected void onCreate(Bundle b) {
		super.onCreate(b);
		Probe.run(this);
		if ("probe".equals(System.getenv("AVTEST"))) {
			finish();
			return;
		}
		String mode = System.getenv("AVTEST");
		if ("videoview".equals(mode) || "mediaplayer".equals(mode)) {
			ptest = new PlayerTest(this);
			try {
				if ("videoview".equals(mode))
					ptest.startVideoView();
				else
					ptest.startMediaPlayer();
			} catch (Exception e) {
				System.out.println("AVPLAY failed: " + e);
			}
			return;
		}
		SurfaceView v = new SurfaceView(this);
		v.getHolder().addCallback(this);
		setContentView(v);
	}

	@Override
	public void surfaceCreated(SurfaceHolder h) {
		if (player == null) {
			player = new SyncPlayer(getAssets(), h.getSurface());
			player.start();
		}
	}

	@Override
	public void surfaceChanged(SurfaceHolder h, int format, int w, int hh) {}

	@Override
	public void surfaceDestroyed(SurfaceHolder h) {
		if (player != null)
			player.stop();
		player = null;
	}

	@Override
	public boolean onKeyDown(int code, KeyEvent e) {
		if (code == KeyEvent.KEYCODE_BACK) {
			finish();
			return true;
		}
		return super.onKeyDown(code, e);
	}

	@Override
	protected void onDestroy() {
		if (ptest != null)
			ptest.stop();
		if (player != null)
			player.stop();
		player = null;
		super.onDestroy();
		System.exit(0);
	}
}
