package com.atl.uitest;

import android.graphics.Shader;
import android.graphics.RadialGradient;
import android.graphics.Paint;
import android.graphics.LinearGradient;
import android.graphics.Canvas;
import android.content.res.ColorStateList;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.ColorMatrix;
import android.graphics.ColorMatrixColorFilter;
import android.graphics.Matrix;
import android.graphics.PorterDuff;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.StateListDrawable;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageButton;
import android.widget.ImageView;

/* What an ImageView does to its picture: tints and colour filters, scale types, adjustViewBounds. */
final class Pictures extends FrameLayout {
	final MainActivity a;

	Pictures(MainActivity a) {
		super(a);
		this.a = a;
	}

	void expect(String name, int x, int y, int color) { a.tile(name, x, y + 40, 0, 0, color); }

	/* left half red, right half blue */
	static Bitmap picture(int w, int h) {
		int[] p = new int[w * h];
		for (int i = 0; i < p.length; i++)
			p[i] = i % w < w / 2 ? Color.RED : Color.BLUE;
		return Bitmap.createBitmap(p, w, h, Bitmap.Config.ARGB_8888);
	}

	static Bitmap plain(int color) {
		int[] p = new int[1600];
		java.util.Arrays.fill(p, color);
		return Bitmap.createBitmap(p, 40, 40, Bitmap.Config.ARGB_8888);
	}

	ImageView image(ImageView v, int x, int y, int w, int h, ImageView.ScaleType type) {
		v.setScaleType(type);
		addView(v, a.at(x, y, w, h));
		return v;
	}

	ImageView image(int x) { return image(new ImageView(a), x, 20, 100, 100, ImageView.ScaleType.FIT_CENTER); }

	void start() {
		a.root.addView(this, a.at(0, 40, 1400, 640));
		setBackgroundColor(Color.WHITE);

		ImageView v = image(20);
		v.setImageBitmap(plain(Color.WHITE));
		v.setColorFilter(Color.GREEN);
		expect("filter-bitmap", 70, 70, Color.GREEN);

		v = image(140);
		v.setColorFilter(Color.GREEN, PorterDuff.Mode.MULTIPLY);
		v.setImageDrawable(new BitmapDrawable(getResources(), plain(Color.YELLOW)));
		expect("filter-multiply", 190, 70, Color.GREEN);

		v = image(260);
		Drawable d = new BitmapDrawable(getResources(), plain(Color.WHITE));
		v.setImageDrawable(d);
		d.setTint(Color.RED);
		expect("tint-shown-drawable", 310, 70, Color.RED);

		v = image(380);
		v.setImageBitmap(plain(Color.WHITE));
		v.setImageTintList(ColorStateList.valueOf(Color.BLUE));
		expect("tint-list", 430, 70, Color.BLUE);

		final ImageView cleared = image(500);
		cleared.setImageBitmap(plain(Color.RED));
		cleared.setColorFilter(Color.GREEN);
		postDelayed(new Runnable() {
			@Override public void run() { cleared.clearColorFilter(); }
		}, 500);
		expect("filter-taken-off", 550, 70, Color.RED);

		v = image(620);
		v.setImageBitmap(plain(Color.RED));
		ColorMatrix swap = new ColorMatrix(new float[] {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0});
		v.setColorFilter(new ColorMatrixColorFilter(swap));
		expect("filter-matrix", 670, 70, Color.BLUE);

		StateListDrawable states = new StateListDrawable();
		states.addState(new int[] {android.R.attr.state_selected}, new BitmapDrawable(getResources(), plain(Color.WHITE)));
		states.addState(new int[0], new BitmapDrawable(getResources(), plain(Color.WHITE)));
		final ImageView selector = image(740);
		selector.setImageDrawable(states);
		states.setTint(Color.GREEN);
		postDelayed(new Runnable() {
			@Override public void run() { selector.setSelected(true); }
		}, 500);
		expect("tint-selector", 790, 70, Color.GREEN);

		v = image(new ImageButton(a), 860, 20, 100, 100, ImageView.ScaleType.FIT_CENTER);
		v.setBackground(null);
		v.setImageBitmap(plain(Color.WHITE));
		v.setColorFilter(Color.RED);
		expect("filter-button", 910, 70, Color.RED);

		if (((BitmapDrawable)v.getDrawable()).getBitmap().getWidth() != 40)
			throw new AssertionError("getDrawable");

		/* a 100x50 picture in 200x200 views */
		Bitmap p = picture(100, 50);
		image(new ImageView(a), 20, 160, 200, 200, ImageView.ScaleType.FIT_START).setImageBitmap(p);
		expect("start-top", 70, 180, Color.RED);
		expect("start-below", 70, 280, Color.WHITE);
		image(new ImageView(a), 240, 160, 200, 200, ImageView.ScaleType.FIT_END).setImageBitmap(p);
		expect("end-above", 290, 240, Color.WHITE);
		expect("end-bottom", 390, 340, Color.BLUE);
		image(new ImageView(a), 460, 160, 200, 200, ImageView.ScaleType.CENTER_INSIDE).setImageBitmap(p);
		expect("inside-not-enlarged", 480, 260, Color.WHITE);
		expect("inside-middle", 530, 260, Color.RED);
		v = image(new ImageView(a), 680, 160, 200, 200, ImageView.ScaleType.MATRIX);
		v.setImageBitmap(p);
		Matrix m = new Matrix();
		m.setScale(4, 4);
		m.postTranslate(-200, 100);
		v.setImageMatrix(m);
		expect("matrix-above", 780, 200, Color.WHITE);
		expect("matrix-moved", 700, 300, Color.BLUE);
		expect("matrix-cut-off", 670, 300, Color.WHITE);
		v = image(new ImageView(a), 900, 160, 200, 200, ImageView.ScaleType.CENTER_CROP);
		v.setImageBitmap(p);
		v.setScaleType(ImageView.ScaleType.FIT_CENTER);
		expect("center-again", 950, 180, Color.WHITE);
		/* an image that asks its canvas how large it is drawn, as animations do to choose the size of their buffers */
		v = image(new ImageView(a), 400, 400, 200, 200, ImageView.ScaleType.FIT_CENTER);
		v.setImageDrawable(new Asks());
		expect("canvas-knows-scale", 500, 500, Color.GREEN);
		/* a layout with both: the scale type counts, adjustViewBounds alone would make it FIT_CENTER */
		v = (ImageView)a.getLayoutInflater().inflate(R.layout.crop, this, false);
		v.setImageBitmap(p);
		addView(v, a.at(1120, 160, 200, 200));
		expect("adjusted-and-cropped", 1170, 180, Color.RED);

		v = new ImageView(a);
		v.setAdjustViewBounds(true);
		v.setBackgroundColor(Color.GREEN);
		v.setImageBitmap(p);
		addView(v, a.at(20, 400, 300, ViewGroup.LayoutParams.WRAP_CONTENT));
		expect("adjusted-picture", 70, 540, Color.RED);
		expect("adjusted-end", 70, 560, Color.WHITE);
		/* gradients that change from red to green in their middle, moved after the paint has them: green at the left edge */
		gradient("gradient-moved", 40, new LinearGradient(0, 0, 100, 0, CUT, CUT_AT, Shader.TileMode.CLAMP), -80);
		gradient("round-gradient-moved", 200, new RadialGradient(100, 50, 100, CUT, CUT_AT, Shader.TileMode.CLAMP), 100);
		postDelayed(new MainActivity.Step(a, 99), 1500);
	}

	/* 1000x1000, shown in 200x200: green when the canvas says so */
	static final class Asks extends Drawable {
		@Override public int getIntrinsicWidth() { return 1000; }
		@Override public int getIntrinsicHeight() { return 1000; }
		@Override public void draw(Canvas c) {
			float[] m = new float[9];
			c.getMatrix().getValues(m);
			Paint p = new Paint();
			p.setColor(Math.abs(m[Matrix.MSCALE_X] - 0.2f) < 0.01f && Math.abs(m[Matrix.MSCALE_Y] - 0.2f) < 0.01f ? Color.GREEN : Color.RED);
			c.drawRect(getBounds(), p);
		}
		@Override public void setAlpha(int alpha) {}
		@Override public void setColorFilter(android.graphics.ColorFilter filter) {}
		@Override public int getOpacity() { return android.graphics.PixelFormat.OPAQUE; }
	}

	static final int[] CUT = {Color.RED, Color.RED, Color.GREEN, Color.GREEN};
	static final float[] CUT_AT = {0, 0.5f, 0.5f, 1};

	void gradient(String name, int x, Shader shader, float move) {
		final Paint p = new Paint();
		p.setShader(shader);
		Matrix m = new Matrix();
		m.setTranslate(move, 0);
		shader.setLocalMatrix(m);
		a.root.addView(new View(a) {
			@Override protected void onDraw(Canvas c) { c.drawRect(0, 0, 100, 100, p); }
		}, a.at(x, 900, 100, 100));
		a.tile(name, x + 20, 950, 0, 0, Color.GREEN);
	}
}
