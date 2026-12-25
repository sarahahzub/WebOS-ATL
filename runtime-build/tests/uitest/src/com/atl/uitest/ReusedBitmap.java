package com.atl.uitest;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.util.Log;
import android.widget.ImageView;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;

/** Image loaders keep old bitmaps and give one a new, smaller size for the next picture (Bitmap.reconfigure). */
final class ReusedBitmap {
	private static final int OK = 0xff22cc66, WRONG = 0xffcc2222;
	private final MainActivity a;

	ReusedBitmap(MainActivity a) { this.a = a; }

	void start() {
		Bitmap b = Bitmap.createBitmap(200, 100, Bitmap.Config.ARGB_8888);
		int allocated = b.getAllocationByteCount();
		new Canvas(b).drawColor(WRONG);
		b.reconfigure(100, 60, Bitmap.Config.ARGB_8888);
		b.eraseColor(0);
		boolean size = b.getWidth() == 100 && b.getHeight() == 60 && b.getByteCount() == 100 * 60 * 4;
		boolean kept = b.getAllocationByteCount() == allocated;
		Log.i(MainActivity.T, "reconfigured to " + b.getWidth() + "x" + b.getHeight() + ", allocated " + allocated + " -> "
		      + b.getAllocationByteCount());
		Paint p = new Paint();
		p.setColor(size && kept ? OK : WRONG);
		new Canvas(b).drawRect(0, 0, 100, 60, p);
		show(b, "reused-bitmap-fills-view", 40);

		/* a picture decoded into the kept bitmap, which then takes its first size again */
		boolean again = false;
		try {
			Bitmap small = Bitmap.createBitmap(50, 30, Bitmap.Config.ARGB_8888);
			new Canvas(small).drawColor(OK);
			ByteArrayOutputStream png = new ByteArrayOutputStream();
			small.compress(Bitmap.CompressFormat.PNG, 100, png);
			BitmapFactory.Options o = new BitmapFactory.Options();
			o.inBitmap = b;
			Bitmap d = BitmapFactory.decodeStream(new ByteArrayInputStream(png.toByteArray()), null, o);
			boolean decoded = d == b && b.getWidth() == 50 && b.getHeight() == 30 && b.getAllocationByteCount() == allocated;
			b.reconfigure(200, 100, Bitmap.Config.ARGB_8888);
			again = decoded && b.getWidth() == 200 && b.getHeight() == 100;
		} catch (Exception e) {
			Log.i(MainActivity.T, "decoding into it: " + e);
		}
		boolean refused = false;
		try {
			b.reconfigure(201, 100, Bitmap.Config.ARGB_8888);
		} catch (IllegalArgumentException e) {
			refused = true;
		}
		Log.i(MainActivity.T, "first size again " + again + ", more than it holds refused " + refused);
		Bitmap c = Bitmap.createBitmap(30, 18, Bitmap.Config.ARGB_8888);
		new Canvas(c).drawColor(again && refused ? OK : WRONG);
		show(c, "reused-bitmap-decode", 300);
	}

	/* the picture's last third is looked at: a bitmap that kept its old size leaves it empty */
	private void show(Bitmap b, String name, int y) {
		ImageView v = new ImageView(a);
		v.setScaleType(ImageView.ScaleType.FIT_XY);
		v.setImageBitmap(b);
		a.root.addView(v, a.at(0, y, 300, 180));
		a.tile(name, 200, y + 120, 100, 60, OK);
	}
}
