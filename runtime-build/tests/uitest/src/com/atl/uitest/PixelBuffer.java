package com.atl.uitest;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.util.Log;
import android.widget.ImageView;
import java.nio.Buffer;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.IntBuffer;
import java.nio.ShortBuffer;

/** Apps that render frames themselves copy them into a Bitmap an ImageView shows (Bitmap.copyPixelsFromBuffer). */
final class PixelBuffer {
	private static final int OK = 0xff22cc66, WRONG = 0xffcc2222, W = 60, H = 36;
	private final MainActivity a;

	PixelBuffer(MainActivity a) { this.a = a; }

	void start() {
		/* bytes R, G, B, A; the buffer starts behind 8 other bytes */
		ByteBuffer rgba = ByteBuffer.allocateDirect(8 + W * H * 4);
		rgba.position(8);
		for (int i = 0; i < W * H; i++)
			rgba.put((byte)0x22).put((byte)0xcc).put((byte)0x66).put((byte)0xff);
		rgba.position(8);
		show("pixel-buffer-frame", copy(rgba, Bitmap.Config.ARGB_8888), 40);

		short[] green = new short[W * H];
		java.util.Arrays.fill(green, (short)(0x22 >> 3 << 11 | 0xcc >> 2 << 5 | 0x66 >> 3));
		show("pixel-buffer-565", copy(ShortBuffer.wrap(green), Bitmap.Config.RGB_565), 260);

		/* and back: half transparent red is stored multiplied by its alpha */
		Bitmap b = Bitmap.createBitmap(W, H, Bitmap.Config.ARGB_8888);
		int[] half = new int[W * H];
		java.util.Arrays.fill(half, 0x80ff0000);
		b.setPixels(half, 0, W, 0, 0, W, H);
		IntBuffer out = ByteBuffer.allocateDirect(W * H * 4 + 4).order(ByteOrder.LITTLE_ENDIAN).asIntBuffer();
		b.copyPixelsToBuffer(out);
		int stored = out.get(0);
		boolean multiplied = out.position() == W * H && (stored & 0xff) >= 0x7f && (stored & 0xff) <= 0x81 && stored >>> 24 == 0x80;
		out.position(0);
		Bitmap c = Bitmap.createBitmap(W, H, Bitmap.Config.ARGB_8888);
		c.copyPixelsFromBuffer(out);
		int p = c.getPixel(5, 5);
		boolean same = Color.alpha(p) == 0x80 && Color.red(p) >= 0xfd && Color.green(p) == 0;
		ShortBuffer few = ShortBuffer.allocate(W * H - 1);
		boolean refused = false;
		try {
			Bitmap.createBitmap(W, H, Bitmap.Config.RGB_565).copyPixelsFromBuffer(few);
		} catch (RuntimeException e) {
			refused = true;
		}
		Bitmap back = Bitmap.createBitmap(W, H, Bitmap.Config.RGB_565);
		new Canvas(back).drawColor(0xff0000ff);
		ShortBuffer blue = ShortBuffer.allocate(W * H);
		back.copyPixelsToBuffer(blue);
		boolean packed = blue.position() == W * H && blue.get(W) == 0x1f;
		/* rows are not padded: a buffer of width x height is enough for every width */
		Bitmap odd = Bitmap.createBitmap(W + 1, H, Bitmap.Config.RGB_565), mask = Bitmap.createBitmap(W + 1, H, Bitmap.Config.ALPHA_8);
		short[] last = new short[(W + 1) * H];
		byte[] alpha = new byte[(W + 1) * H], again = new byte[(W + 1) * H];
		for (int i = W; i < last.length; i += W + 1) {
			last[i] = 0x1f;
			alpha[i] = (byte)0xff;
		}
		boolean tight = odd.getRowBytes() == (W + 1) * 2 && mask.getRowBytes() == W + 1;
		try {
			odd.copyPixelsFromBuffer(ShortBuffer.wrap(last));
			mask.copyPixelsFromBuffer(ByteBuffer.wrap(alpha));
			mask.copyPixelsToBuffer(ByteBuffer.wrap(again));
			tight &= odd.getPixel(W, H - 1) == 0xff0000ff && odd.getPixel(W - 1, H - 1) == 0xff000000 && java.util.Arrays.equals(alpha, again)
			         && Color.alpha(mask.getPixel(W, H - 1)) == 0xff && Color.alpha(mask.getPixel(W - 1, H - 1)) == 0;
		} catch (RuntimeException e) {
			Log.i(MainActivity.T, "odd width: " + e);
			tight = false;
		}
		Log.i(MainActivity.T, "odd width " + tight);
		Log.i(MainActivity.T, "stored " + Integer.toHexString(stored) + " " + multiplied + ", read back " + Integer.toHexString(p)
		      + " " + same + ", too few refused " + refused + ", 565 " + packed);
		Bitmap r = Bitmap.createBitmap(W, H, Bitmap.Config.ARGB_8888);
		new Canvas(r).drawColor(multiplied && same && refused && packed && tight ? OK : WRONG);
		show("pixel-buffer-and-back", r, 480);

		/* the view gets the bitmap once, the frame comes later */
		Bitmap frame = Bitmap.createBitmap(W, H, Bitmap.Config.ARGB_8888);
		new Canvas(frame).drawColor(WRONG);
		ImageView v = show("pixel-buffer-later-frame", frame, 700);
		rgba.position(8);
		v.postDelayed(new Frame(v, frame, rgba), 700);

		/* an invalidate() between save() and restore() must not end the drawing */
		Bitmap open = Bitmap.createBitmap(W, H, Bitmap.Config.ARGB_8888);
		new Canvas(open).drawColor(WRONG);
		ImageView w = show("pixel-buffer-open-canvas", open, 880);
		Canvas c2 = new Canvas(open);
		c2.save();
		c2.clipRect(0, 0, W, H);
		c2.drawColor(WRONG);
		w.invalidate();
		c2.drawColor(OK);
		c2.restore();
		w.setImageBitmap(open);
	}

	private Bitmap copy(Buffer pixels, Bitmap.Config config) {
		Bitmap b = Bitmap.createBitmap(W, H, config);
		b.copyPixelsFromBuffer(pixels);
		return pixels.remaining() == 0 ? b : null;
	}

	static final class Frame implements Runnable {
		final ImageView v; final Bitmap b; final Buffer pixels;
		Frame(ImageView v, Bitmap b, Buffer pixels) { this.v = v; this.b = b; this.pixels = pixels; }
		@Override public void run() {
			b.copyPixelsFromBuffer(pixels);
			v.invalidate();
		}
	}

	private ImageView show(String name, Bitmap b, int y) {
		ImageView v = new ImageView(a);
		v.setScaleType(ImageView.ScaleType.FIT_XY);
		v.setImageBitmap(b);
		a.root.addView(v, a.at(0, y, 300, 180));
		a.tile(name, 100, y + 60, 100, 60, OK);
		return v;
	}
}
