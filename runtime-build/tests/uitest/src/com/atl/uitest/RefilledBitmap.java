package com.atl.uitest;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.os.Handler;
import android.util.Log;
import android.view.View;
import java.nio.ByteBuffer;

/** A thread fills a bitmap for every frame while a view draws it, as emulators and video players without a surface do. */
final class RefilledBitmap extends View implements Runnable {
	private static final int OK = 0xff22cc66, WRONG = 0xffcc2222, W = 1280, H = 720, SECONDS = 4;
	private final Bitmap bitmap = Bitmap.createBitmap(W, H, Bitmap.Config.RGB_565);
	private final Rect all = new Rect(0, 0, W, H), here = new Rect(0, 0, 640, 360);
	private volatile boolean running = true;
	private final Handler handler;
	private final Runnable done;
	private volatile int drawn;

	RefilledBitmap(Context context, Handler handler, Runnable done) {
		super(context);
		this.handler = handler;
		this.done = done;
	}

	private static Paint paint(int color) {
		Paint p = new Paint();
		p.setColor(color);
		return p;
	}

	/** done runs half a second after the last frame is asked for */
	static void start(MainActivity a, Handler handler, Runnable done) {
		RefilledBitmap v = new RefilledBitmap(a, handler, done);
		a.root.addView(v, a.at(0, 40, 640, 480));
		a.tile("refilled-bitmap", 300, 200, 40, 40, OK);
		a.tile("drawn-meanwhile", 30, 450, 40, 40, OK);
		new Thread(v, "fill").start();
	}

	@Override protected void onDraw(Canvas canvas) {
		canvas.drawBitmap(bitmap, all, here, null);
		drawn++;
		if (running)
			invalidate();
		else /* the thread that fills the bitmap must not keep the view waiting */
			canvas.drawRect(0, 380, 100, 480, paint(drawn >= 10 ? OK : WRONG));
	}

	/* the first frame can take seconds with software OpenGL: what is counted starts after it */
	private void waitForFirstFrames() {
		for (int i = 0; i < 100 && drawn < 3; i++) {
			try {
				Thread.sleep(100);
			} catch (InterruptedException e) {
				return;
			}
		}
		drawn = 0;
	}

	@Override public void run() {
		waitForFirstFrames();
		byte[] frame = new byte[W * H * 2];
		int green = 0x22 >> 3 << 11 | 0xcc >> 2 << 5 | 0x66 >> 3;
		for (int i = 0; i < frame.length; i += 2) {
			frame[i] = (byte)green;
			frame[i + 1] = (byte)(green >> 8);
		}
		ByteBuffer pixels = ByteBuffer.allocateDirect(frame.length);
		pixels.put(frame);
		int filled = 0;
		for (long end = System.nanoTime() + SECONDS * 1000000000L; System.nanoTime() < end; filled++) {
			pixels.position(0);
			bitmap.copyPixelsFromBuffer(pixels);
		}
		running = false;
		postInvalidate();
		Log.i(MainActivity.T, "filled " + filled + " times, drawn " + drawn + " times");
		handler.postDelayed(done, 500);
	}
}
