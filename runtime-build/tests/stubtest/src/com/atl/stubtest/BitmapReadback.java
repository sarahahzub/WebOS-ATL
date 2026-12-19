package com.atl.stubtest;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import java.io.ByteArrayOutputStream;
import java.util.concurrent.Callable;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;

/** A worker must be able to materialize a bitmap while the main thread is busy. */
final class BitmapReadback implements Callable<Integer> {
	private static final int SIZE = 192; // Above the 64 KiB texture upload threshold.

	private final Bitmap target;

	private BitmapReadback(Bitmap target) {
		this.target = target;
	}

	@Override public Integer call() {
		png(target);
		return target.getPixel(SIZE / 2, SIZE / 2);
	}

	private static byte[] png(Bitmap bitmap) {
		ByteArrayOutputStream out = new ByteArrayOutputStream();
		if (!bitmap.compress(Bitmap.CompressFormat.PNG, 100, out))
			throw new IllegalStateException("PNG encoding failed");
		return out.toByteArray();
	}

	static void check() {
		try {
			Bitmap input = Bitmap.createBitmap(SIZE, SIZE, Bitmap.Config.ARGB_8888);
			input.eraseColor(Color.RED);
			byte[] bytes = png(input);
			Bitmap decoded = BitmapFactory.decodeByteArray(bytes, 0, bytes.length);
			Bitmap target = Bitmap.createBitmap(SIZE, SIZE, Bitmap.Config.ARGB_8888);
			new Canvas(target).drawBitmap(decoded, 0, 0, null);

			// The timeout lets the main loop resume even on affected builds.
			FutureTask<Integer> read = new FutureTask<>(new BitmapReadback(target));
			new Thread(read, "BitmapReadback").start();
			int pixel = read.get(2, TimeUnit.SECONDS);
			MainActivity.check("bitmap-worker-readback", pixel == Color.RED, Integer.toHexString(pixel));
		} catch (TimeoutException e) {
			MainActivity.check("bitmap-worker-readback", false, "timed out with UI thread busy");
		} catch (InterruptedException e) {
			Thread.currentThread().interrupt();
			MainActivity.check("bitmap-worker-readback", false, e);
		} catch (Exception e) {
			MainActivity.check("bitmap-worker-readback", false, e);
		}
	}
}
