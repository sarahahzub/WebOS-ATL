package com.atl.uitest;

import android.graphics.Color;
import android.graphics.Matrix;
import android.opengl.GLU;
import android.view.KeyEvent;
import android.view.View;
import android.widget.FrameLayout;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;
import javax.microedition.khronos.egl.EGL10;
import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.egl.EGLContext;
import javax.microedition.khronos.egl.EGLDisplay;
import javax.microedition.khronos.egl.EGLSurface;
import javax.microedition.khronos.opengles.GL10;
import javax.microedition.khronos.opengles.GL11;

/* Calls that crashed an app because they had no native: a green square for each group that works. */
final class Calls {
	final MainActivity a;
	int x = 20;

	Calls(MainActivity a) { this.a = a; }

	static void same(String what, float[] got, float... want) {
		for (int i = 0; i < want.length; i++)
			if (Math.abs(got[i] - want[i]) > 0.01f)
				throw new AssertionError(what + "[" + i + "] is " + got[i] + ", not " + want[i]);
	}

	interface Check { void run() throws Exception; }

	void check(String name, Check c) {
		boolean ok = false;
		try {
			c.run();
			ok = true;
		} catch (Throwable t) {
			android.util.Log.e("uitest", name, t);
		}
		View v = new View(a);
		v.setBackgroundColor(ok ? Color.GREEN : Color.RED);
		a.root.addView(v, a.at(x, 60, 100, 100));
		a.tile(name, x, 60, 100, 100, Color.GREEN);
		x += 120;
	}

	static float[] values(Matrix m) {
		float[] v = new float[9];
		m.getValues(v);
		return v;
	}

	void start() {
		check("colours", new Check() {
			@Override public void run() {
				float[] hsv = new float[3];
				int[] colours = {Color.RED, Color.GREEN, Color.BLUE, 0xffff0080, 0xff808080};
				float[] hues = {0, 120, 240, 329.88f, 0};
				for (int i = 0; i < hues.length; i++) {
					Color.RGBToHSV(Color.red(colours[i]), Color.green(colours[i]), Color.blue(colours[i]), hsv);
					same("hue " + i, hsv, hues[i]);
					if (Color.HSVToColor(hsv) != colours[i])
						throw new AssertionError("back to " + Integer.toHexString(Color.HSVToColor(hsv)));
				}
				same("luminance", new float[] {Color.luminance(Color.GREEN), Color.luminance(0xff808080)}, 0.7152f, 0.2159f);
			}
		});
		check("paint-and-bitmap", new Check() {
			@Override public void run() {
				android.graphics.Paint p = new android.graphics.Paint();
				p.setTextSize(40);
				float line = p.getFontSpacing();
				if (line < 40 || line > 70)
					throw new AssertionError("spacing " + line);
				android.graphics.Bitmap b = android.graphics.Bitmap.createBitmap(40, 20, android.graphics.Bitmap.Config.ARGB_8888);
				android.graphics.Canvas c = new android.graphics.Canvas(b);
				c.drawRGB(0, 0, 255);
				c.skew(1, 0); /* x + y: at the bottom the square is 20 further right */
				p.setColor(Color.GREEN);
				p.setAntiAlias(false);
				c.drawRect(0, 0, 10, 20, p);
				if (b.getPixel(5, 1) != Color.GREEN || b.getPixel(5, 18) != Color.BLUE || b.getPixel(23, 18) != Color.GREEN)
					throw new AssertionError("skew " + Integer.toHexString(b.getPixel(5, 1)) + " " + Integer.toHexString(b.getPixel(5, 18)));
				android.graphics.Bitmap same = b.copy(b.getConfig(), true);
				if (!b.sameAs(same))
					throw new AssertionError("a copy is not the same");
				same.setPixel(3, 3, Color.RED);
				if (b.sameAs(same))
					throw new AssertionError("another picture is the same");
			}
		});
		check("volume", new Check() {
			@Override public void run() {
				android.media.AudioManager m = (android.media.AudioManager)a.getSystemService(android.content.Context.AUDIO_SERVICE);
				int music = android.media.AudioManager.STREAM_MUSIC, full = m.getStreamMaxVolume(music);
				m.setStreamVolume(music, full, 0);
				m.adjustStreamVolume(music, android.media.AudioManager.ADJUST_LOWER, 0);
				int lower = m.getStreamVolume(music);
				m.adjustStreamVolume(music, android.media.AudioManager.ADJUST_MUTE, 0);
				boolean muted = m.isStreamMute(music);
				m.adjustStreamVolume(music, android.media.AudioManager.ADJUST_UNMUTE, 0);
				int back = m.getStreamVolume(music);
				m.setStreamVolume(music, full, 0);
				if (lower >= full || lower <= 0 || !muted || back != lower)
					throw new AssertionError(full + ", " + lower + ", " + muted + ", " + back);
			}
		});
		check("audio-session", new Check() {
			@Override public void run() {
				android.media.AudioManager m = (android.media.AudioManager)a.getSystemService(android.content.Context.AUDIO_SERVICE);
				int id = m.generateAudioSessionId();
				if (id <= 0 || m.generateAudioSessionId() == id)
					throw new AssertionError("session " + id);
				android.media.AudioFormat f = new android.media.AudioFormat.Builder().setSampleRate(48000).setEncoding(2)
				        .setChannelMask(android.media.AudioFormat.CHANNEL_OUT_STEREO).build();
				android.media.AudioAttributes u = new android.media.AudioAttributes.Builder().setUsage(1).build();
				android.media.AudioTrack given = new android.media.AudioTrack.Builder().setAudioAttributes(u).setAudioFormat(f)
				        .setBufferSizeInBytes(19200).setSessionId(id).build();
				android.media.AudioTrack own = new android.media.AudioTrack.Builder().setAudioAttributes(u).setAudioFormat(f)
				        .setBufferSizeInBytes(19200).build();
				int g = given.getAudioSessionId(), o = own.getAudioSessionId();
				given.play();
				android.media.AudioDeviceInfo d = given.getRoutedDevice();
				given.release();
				own.release();
				if (g != id || o <= 0 || o == id || d == null || !d.isSink())
					throw new AssertionError("asked " + id + ", got " + g + ", own " + o + ", device " + d);
			}
		});
		check("matrix", new Check() {
			@Override public void run() {
				Matrix m = new Matrix();
				m.setScale(2, 3);
				same("copy", values(new Matrix(m)), 2, 0, 0, 0, 3, 0);
				same("radius", new float[] {m.mapRadius(10)}, 24.49f);
				m.postSkew(0.5f, 0);
				same("postSkew", values(m), 2, 1.5f, 0, 0, 3, 0);
				m.setScale(2, 3);
				m.preSkew(0.5f, 0);
				same("preSkew", values(m), 2, 1, 0, 0, 3, 0);
				m.setSkew(0.5f, 0, 0, 10);
				same("setSkew", values(m), 1, 0.5f, -5, 0, 1, 0);
				m.setSinCos(1, 0, 10, 0);
				same("setSinCos", values(m), 0, -1, 10, 1, 0, -10);
			}
		});
		check("keys", new Check() {
			@Override public void run() {
				if (!new KeyEvent(0, KeyEvent.KEYCODE_BACK).isSystem() || new KeyEvent(0, KeyEvent.KEYCODE_A).isSystem())
					throw new AssertionError("isSystem");
				android.view.KeyCharacterMap.load(-1).getEvents("a".toCharArray());
				android.os.Process.sendSignal(android.os.Process.myPid(), 0);
			}
		});
		check("gl10", new Check() {
			@Override public void run() { gl(); }
		});
		a.root.postDelayed(new MainActivity.Step(a, 99), 1500);
	}

	/* a green triangle over the middle, in perspective, from a buffer, with OpenGL ES 1 */
	void gl() {
		EGL10 egl = (EGL10)EGLContext.getEGL();
		EGLDisplay d = egl.eglGetDisplay(EGL10.EGL_DEFAULT_DISPLAY);
		egl.eglInitialize(d, new int[2]);
		EGLConfig[] c = new EGLConfig[1];
		int[] n = new int[1];
		egl.eglChooseConfig(d, new int[] {EGL10.EGL_SURFACE_TYPE, EGL10.EGL_PBUFFER_BIT, 0x3040, 1, EGL10.EGL_RED_SIZE, 8, EGL10.EGL_GREEN_SIZE, 8, EGL10.EGL_BLUE_SIZE, 8, EGL10.EGL_NONE}, c, 1, n);
		EGLContext context = egl.eglCreateContext(d, c[0], EGL10.EGL_NO_CONTEXT, new int[] {EGL10.EGL_NONE});
		EGLSurface s = egl.eglCreatePbufferSurface(d, c[0], new int[] {EGL10.EGL_WIDTH, 64, EGL10.EGL_HEIGHT, 64, EGL10.EGL_NONE});
		if (!egl.eglMakeCurrent(d, s, s, context))
			throw new AssertionError("no OpenGL ES 1 here: " + n[0] + " configs, error " + egl.eglGetError());
		try {
			GL11 gl = (GL11)context.getGL();
			if (!gl.glGetString(GL10.GL_VERSION).contains("OpenGL ES"))
				throw new AssertionError(gl.glGetString(GL10.GL_VERSION));
			gl.glViewport(0, 0, 64, 64);
			gl.glClearColor(0, 0, 1, 1);
			gl.glClearDepthf(1);
			gl.glDepthRangef(0, 1);
			gl.glClear(GL10.GL_COLOR_BUFFER_BIT | GL10.GL_DEPTH_BUFFER_BIT);
			gl.glMatrixMode(GL10.GL_PROJECTION);
			gl.glLoadIdentity();
			GLU.gluPerspective(gl, 45, 1, 1, 100);
			gl.glMatrixMode(GL10.GL_MODELVIEW);
			gl.glLoadIdentity();
			gl.glTranslatex(0, 0, -5 << 16);
			FloatBuffer f = ByteBuffer.allocateDirect(36).order(ByteOrder.nativeOrder()).asFloatBuffer();
			f.put(new float[] {-1, -1, 0, 1, -1, 0, 0, 1, 0}).position(0);
			int[] id = new int[1];
			gl.glGenBuffers(1, id, 0);
			gl.glBindBuffer(GL11.GL_ARRAY_BUFFER, id[0]);
			gl.glBufferData(GL11.GL_ARRAY_BUFFER, 36, f, GL11.GL_STATIC_DRAW);
			gl.glEnableClientState(GL10.GL_VERTEX_ARRAY);
			gl.glVertexPointer(3, GL10.GL_FLOAT, 0, 0);
			gl.glColor4x(0, 1 << 16, 0, 1 << 16);
			gl.glDrawArrays(GL10.GL_TRIANGLES, 0, 3);
			gl.glDeleteBuffers(1, id, 0);
			ByteBuffer p = ByteBuffer.allocateDirect(4);
			gl.glReadPixels(32, 32, 1, 1, GL10.GL_RGBA, GL10.GL_UNSIGNED_BYTE, p);
			same("middle", new float[] {p.get(0) & 255, p.get(1) & 255, p.get(2) & 255}, 0, 255, 0);
			gl.glReadPixels(2, 60, 1, 1, GL10.GL_RGBA, GL10.GL_UNSIGNED_BYTE, p);
			same("corner", new float[] {p.get(0) & 255, p.get(1) & 255, p.get(2) & 255}, 0, 0, 255);
			if (gl.glGetError() != 0)
				throw new AssertionError("glGetError");
		} finally {
			egl.eglMakeCurrent(d, EGL10.EGL_NO_SURFACE, EGL10.EGL_NO_SURFACE, EGL10.EGL_NO_CONTEXT);
		}
	}
}
