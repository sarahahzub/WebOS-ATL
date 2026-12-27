package com.atl.stubtest;

import android.app.Activity;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Rect;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioTrack;
import android.media.MediaCodec;
import android.media.MediaDescription;
import android.media.MediaFormat;
import android.media.MediaMetadata;
import android.media.PlaybackParams;
import android.media.Rating;
import android.media.session.MediaController;
import android.media.session.MediaSession;
import android.media.session.PlaybackState;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Display;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.List;

public class MainActivity extends Activity {
	static int pass, fail;
	static final Handler h = new Handler(Looper.getMainLooper());

	static void check(String name, boolean ok, Object detail) {
		if (ok) pass++; else fail++;
		System.out.println("STUBTEST " + (ok ? "PASS " : "FAIL ") + name + " " + detail);
	}

	static class SessionCb extends MediaSession.Callback {
		final List<String> calls = new ArrayList<String>();
		@Override public void onPlay() { calls.add("play"); }
		@Override public void onPause() { calls.add("pause"); }
		@Override public void onSeekTo(long p) { calls.add("seek" + p); }
		@Override public void onSetRating(Rating r) { calls.add("rating" + r.getStarRating()); }
		@Override public void onCustomAction(String a, Bundle e) { calls.add("custom:" + a); }
	}

	static class CtrlCb extends MediaController.Callback {
		final List<String> calls = new ArrayList<String>();
		@Override public void onPlaybackStateChanged(PlaybackState s) { calls.add("state" + s.getState()); }
		@Override public void onMetadataChanged(MediaMetadata m) { calls.add("meta:" + m.getString(MediaMetadata.METADATA_KEY_TITLE)); }
		@Override public void onSessionEvent(String e, Bundle b) { calls.add("event:" + e); }
	}

	/* a group drawn through Java (it overrides onDraw), children drawn in reverse */
	static class Reversed extends FrameLayout {
		int orderCalls;
		Reversed(Context c) { super(c); setChildrenDrawingOrderEnabled(true); setWillNotDraw(false); }
		@Override protected int getChildDrawingOrder(int n, int i) { orderCalls++; return n - 1 - i; }
		@Override protected void onDraw(Canvas c) { super.onDraw(c); }
	}

	SessionCb scb;
	CtrlCb ccb;
	MediaSession session;
	Reversed rev;
	WebViewAnswers page;
	HorizontalScrollView hsv;

	@Override
	protected void onCreate(Bundle b) {
		super.onCreate(b);
		LinearLayout root = new LinearLayout(this);
		root.setOrientation(LinearLayout.VERTICAL);
		/* drawing order: red then blue, overlapping; reversed: red on top */
		rev = new Reversed(this);
		View red = new View(this); red.setBackgroundColor(Color.RED);
		View blue = new View(this); blue.setBackgroundColor(Color.BLUE);
		rev.addView(red, new FrameLayout.LayoutParams(300, 200));
		FrameLayout.LayoutParams bl = new FrameLayout.LayoutParams(300, 200); bl.leftMargin = 150; bl.topMargin = 50;
		rev.addView(blue, bl);
		root.addView(rev, new LinearLayout.LayoutParams(600, 300));
		/* a horizontal scroll view with a 4000 px row */
		hsv = new HorizontalScrollView(this);
		LinearLayout row = new LinearLayout(this);
		for (int i = 0; i < 20; i++) {
			View v = new View(this);
			v.setBackgroundColor(i % 2 == 0 ? Color.GREEN : Color.YELLOW);
			v.setFocusable(true);
			row.addView(v, new LinearLayout.LayoutParams(200, 150));
		}
		hsv.addView(row);
		root.addView(hsv, new LinearLayout.LayoutParams(1000, 150));
		setContentView(root);
		// Without a web engine, both overloads must stay on the placeholder path.
		android.webkit.WebView web = new android.webkit.WebView(this);
		try {
			web.loadUrl("about:blank");
			web.loadUrl("about:blank", java.util.Collections.singletonMap("Accept", "text/html"));
			check("webview-load-with-headers", true, web.getUrl());
		} catch (UnsatisfiedLinkError e) {
			check("webview-load-with-headers", false, e);
		} finally {
			web.destroy();
		}
		page = new WebViewAnswers(this);
		tests();
		h.postDelayed(new Later(this), 1500);
	}

	void tests() {
		/* Rating, PlaybackParams */
		Rating r = Rating.newStarRating(Rating.RATING_5_STARS, 4.0f);
		check("rating", r != null && r.isRated() && r.getStarRating() == 4.0f && Rating.newHeartRating(true).hasHeart() && Rating.newStarRating(Rating.RATING_3_STARS, 4f) == null, r);
		PlaybackParams pp = new PlaybackParams().allowDefaults().setSpeed(1.5f).setPitch(1.0f);
		check("playbackparams", pp.getSpeed() == 1.5f && pp.getPitch() == 1.0f, pp.getSpeed());
		/* metadata, description, state */
		MediaMetadata md = new MediaMetadata.Builder().putString(MediaMetadata.METADATA_KEY_TITLE, "Song").putLong(MediaMetadata.METADATA_KEY_DURATION, 1234).putRating(MediaMetadata.METADATA_KEY_RATING, r).build();
		check("metadata", "Song".equals(md.getString(MediaMetadata.METADATA_KEY_TITLE)) && md.getLong(MediaMetadata.METADATA_KEY_DURATION) == 1234 && md.getRating(MediaMetadata.METADATA_KEY_RATING) == r, md.size());
		android.os.Parcel p = android.os.Parcel.obtain();
		md.writeToParcel(p, 0); p.setDataPosition(0);
		MediaMetadata md2 = MediaMetadata.CREATOR.createFromParcel(p);
		check("metadata-parcel", "Song".equals(md2.getString(MediaMetadata.METADATA_KEY_TITLE)) && md2.getLong(MediaMetadata.METADATA_KEY_DURATION) == 1234, md2.size());
		MediaDescription d = new MediaDescription.Builder().setMediaId("id7").setTitle("T").setDescription("D").build();
		check("description", "id7".equals(d.getMediaId()) && "T".equals(d.getTitle()) && "D".equals(d.getDescription()), d);
		PlaybackState.CustomAction ca = new PlaybackState.CustomAction.Builder("like", "Like", 1).build();
		PlaybackState st = new PlaybackState.Builder().setState(PlaybackState.STATE_PLAYING, 5000, 1.0f).setActions(PlaybackState.ACTION_PLAY_PAUSE | PlaybackState.ACTION_SEEK_TO).setBufferedPosition(9000).addCustomAction(ca).build();
		check("playbackstate", st.getState() == 3 && st.getPosition() == 5000 && st.getBufferedPosition() == 9000 && st.getCustomActions().size() == 1 && "like".equals(st.getCustomActions().get(0).getAction()) && st.getLastPositionUpdateTime() > 0, st);
		/* session and controller */
		session = new MediaSession(this, "t");
		scb = new SessionCb();
		session.setCallback(scb);
		MediaController c = new MediaController(this, session.getSessionToken());
		ccb = new CtrlCb();
		c.registerCallback(ccb);
		session.setPlaybackState(st);
		session.setMetadata(md);
		session.sendSessionEvent("ev", null);
		check("controller-state", c.getPlaybackState() == st && "Song".equals(c.getMetadata().getString(MediaMetadata.METADATA_KEY_TITLE)) && session.getController().getSessionToken() == session.getSessionToken(), c.getPlaybackState());
		c.getTransportControls().play();
		c.getTransportControls().seekTo(42);
		c.getTransportControls().setRating(r);
		c.getTransportControls().sendCustomAction("like", null);
		c.dispatchMediaButtonEvent(new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE));
		MediaController.PlaybackInfo pi = c.getPlaybackInfo();
		check("playbackinfo", pi != null && pi.getPlaybackType() == MediaController.PlaybackInfo.PLAYBACK_TYPE_LOCAL && pi.getAudioAttributes() != null, pi == null ? null : pi.getMaxVolume());
		/* display */
		Display disp = getWindowManager().getDefaultDisplay();
		Display.HdrCapabilities hc = disp.getHdrCapabilities();
		check("display", hc != null && hc.getSupportedHdrTypes() != null && disp.getState() == Display.STATE_ON, hc == null ? null : hc.getSupportedHdrTypes().length + " hdr types, isHdr " + disp.isHdr());
		/* audio track */
		try {
			int rate = 48000;
			AudioTrack t = new AudioTrack(AudioManager.STREAM_MUSIC, rate, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT, 19200, AudioTrack.MODE_STREAM);
			check("audiotrack-params", t.getPlaybackParams() != null && t.getPlaybackParams().getSpeed() == 1.0f, "");
			boolean threw = false;
			try { t.setPlaybackParams(new PlaybackParams().setSpeed(2.0f)); } catch (IllegalArgumentException e) { threw = true; }
			t.setPlaybackParams(new PlaybackParams());
			check("audiotrack-speed-refused", threw, "");
			t.play();
			ByteBuffer bb = ByteBuffer.allocateDirect(rate / 5 * 4);
			int w = t.write(bb, bb.remaining(), AudioTrack.WRITE_BLOCKING, 123456789L);
			check("audiotrack-write-ts", w == rate / 5 * 4, w);
			t.stop();
			check("audiotrack-stop-state", t.getPlayState() == AudioTrack.PLAYSTATE_STOPPED, t.getPlayState());
			h.postDelayed(new AudioLater(t, rate / 5), 800);
		} catch (Throwable e) {
			check("audiotrack", false, e);
		}
		/* media codec reset */
		try {
			MediaCodec mc = MediaCodec.createDecoderByType("audio/mp4a-latm");
			MediaFormat f = MediaFormat.createAudioFormat("audio/mp4a-latm", 48000, 2);
			f.setByteBuffer("csd-0", ByteBuffer.wrap(new byte[] {0x11, (byte)0x90}));
			mc.configure(f, null, null, 0);
			check("codec-inputformat", mc.getInputFormat().getInteger("sample-rate") == 48000, mc.getInputFormat());
			mc.start();
			mc.reset();
			mc.configure(f, null, null, 0);
			mc.start();
			int idx = mc.dequeueInputBuffer(100000);
			check("codec-reset", idx >= 0, idx);
			mc.release();
		} catch (Throwable e) {
			check("codec-reset", false, e);
		}
		/* views */
		LinearLayout g = new LinearLayout(this);
		for (int i = 0; i < 3; i++) g.addView(new View(this));
		g.removeViews(0, 2);
		check("removeViews", g.getChildCount() == 1, g.getChildCount());
		View z = new View(this);
		z.setElevation(2); z.setZ(10);
		check("setZ", z.getZ() == 10 && z.getTranslationZ() == 8, z.getZ());
		z.setFocusableInTouchMode(true);
		check("focusableInTouchMode", z.isFocusableInTouchMode(), "");
	}

	static class AudioLater implements Runnable {
		final AudioTrack t; final int frames;
		AudioLater(AudioTrack t, int frames) { this.t = t; this.frames = frames; }
		public void run() {
			int head = t.getPlaybackHeadPosition();
			check("audiotrack-drained-after-stop", head == frames, head + " of " + frames);
			t.play();
			int h2 = t.getPlaybackHeadPosition();
			check("audiotrack-head-restarts", h2 == 0, h2);

			// Reuse the track with 40 ms of silence, below its 100 ms start threshold.
			ByteBuffer shortClip = ByteBuffer.allocateDirect(1920 * 4);
			int written = t.write(shortClip, shortClip.remaining(), AudioTrack.WRITE_BLOCKING);
			check("audiotrack-short-write", written == 1920 * 4, written);
			t.stop();
			h.postDelayed(new ShortDrain(t), 500);
		}
	}

	static class ShortDrain implements Runnable {
		final AudioTrack t;
		ShortDrain(AudioTrack t) { this.t = t; }
		public void run() {
			int head = t.getPlaybackHeadPosition();
			check("audiotrack-short-drained", head == 1920, head);
			t.play();
			int restart = t.getPlaybackHeadPosition();
			check("audiotrack-short-restarts", restart == 0, restart);
			t.release();
		}
	}

	static class Later implements Runnable {
		final MainActivity a;
		Later(MainActivity a) { this.a = a; }
		public void run() {
			check("session-callbacks", a.scb.calls.contains("play") && a.scb.calls.contains("seek42") && a.scb.calls.contains("rating4.0") && a.scb.calls.contains("custom:like") && a.scb.calls.contains("pause"), a.scb.calls);
			check("controller-callbacks", a.ccb.calls.contains("state3") && a.ccb.calls.contains("meta:Song") && a.ccb.calls.contains("event:ev"), a.ccb.calls);
			check("drawing-order-used", a.rev.orderCalls > 0, a.rev.orderCalls);
			/* horizontal scroll */
			check("hsv-can-scroll", a.hsv.canScrollHorizontally(1), a.hsv.getWidth() + " wide, child " + a.hsv.getChildAt(0).getWidth());
			a.hsv.scrollTo(700, 0);
			check("hsv-scrollTo", a.hsv.getScrollX() == 700, a.hsv.getScrollX());
			ViewGroup row = (ViewGroup)a.hsv.getChildAt(0);
			View far = row.getChildAt(15); /* 3000..3200 */
			far.requestRectangleOnScreen(new Rect(0, 0, far.getWidth(), far.getHeight()));
			check("hsv-requestRectangleOnScreen", a.hsv.getScrollX() >= 3200 - 1000 && a.hsv.getScrollX() <= 3000, a.hsv.getScrollX());
			a.hsv.fullScroll(View.FOCUS_LEFT);
			check("hsv-fullScroll", a.hsv.getScrollX() == 0, a.hsv.getScrollX());
			h.postDelayed(new Done(a), 800);
		}
	}

	static class Done implements Runnable {
		final MainActivity a;
		Done(MainActivity a) { this.a = a; }
		public void run() {
			BitmapReadback.check();
			a.page.check();
			try {
				NetworkCalls.check(a);
			} catch (InterruptedException e) {
				check("network", false, e);
			}
			System.out.println("STUBTEST DONE pass=" + pass + " fail=" + fail);
		}
	}
}
