package com.atl.uitest;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.RenderNode;
import android.util.TypedValue;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.TextView;

/** A parent that records its children once and again only when one of them changed, as a Compose layer does. */
final class RecordedViews {
	private static final int OK = 0xff22cc66, WRONG = 0xffcc2222, W = 300, H = 200;
	private static final String BLOCKS = "\u2588\u2588\u2588\u2588\u2588\u2588";
	private final MainActivity a;
	private int n;

	RecordedViews(MainActivity a) { this.a = a; }

	static final class Keeper extends FrameLayout {
		private final RenderNode node = new RenderNode("kept");
		private boolean changed = true;

		Keeper(Context context) { super(context); }

		@Override public void onDescendantInvalidated(View child, View target) {
			super.onDescendantInvalidated(child, target);
			changed = true;
			invalidate();
		}

		@Override protected void dispatchDraw(Canvas canvas) {
			if (changed) {
				node.setPosition(0, 0, getWidth(), getHeight());
				super.dispatchDraw(node.beginRecording(getWidth(), getHeight()));
				node.endRecording();
				changed = false;
			}
			canvas.drawRenderNode(node);
		}
	}

	/** a right view and what lies above it, which has to go away */
	private View covered(String name) {
		View below = new View(a), cover = new View(a);
		below.setBackgroundColor(OK);
		cover.setBackgroundColor(WRONG);
		FrameLayout group = new FrameLayout(a);
		group.addView(below, new FrameLayout.LayoutParams(W, H));
		group.addView(cover, new FrameLayout.LayoutParams(W, H));
		show(name, group);
		return cover;
	}

	private <V extends View> V show(String name, V v) {
		Keeper k = new Keeper(a);
		k.addView(v, new FrameLayout.LayoutParams(W, H));
		int x = n % 4 * 340, y = 40 + n / 4 * 240;
		n++;
		a.root.addView(k, a.at(x, y, W, H));
		a.tile(name, x + 100, y + 80, 40, 40, OK);
		return v;
	}

	private Bitmap picture(int color) {
		Bitmap b = Bitmap.createBitmap(30, 20, Bitmap.Config.ARGB_8888);
		new Canvas(b).drawColor(color);
		return b;
	}

	private TextView text(int color) {
		TextView t = new TextView(a);
		t.setTextSize(TypedValue.COMPLEX_UNIT_PX, 170);
		t.setTextColor(color);
		t.setBackgroundColor(color);
		t.setText(BLOCKS);
		return t;
	}

	static final class Change implements Runnable {
		final View[] v; final Bitmap picture;
		Change(View[] v, Bitmap picture) { this.v = v; this.picture = picture; }
		@Override public void run() {
			v[0].setVisibility(View.INVISIBLE);
			v[1].setVisibility(View.GONE);
			v[2].setAlpha(0);
			v[3].setTranslationX(W);
			v[4].setBackgroundColor(OK);
			((ImageView)v[5]).setImageBitmap(picture);
			((TextView)v[6]).setTextColor(OK);
			((TextView)v[6]).setBackgroundColor(OK);
			v[7].setVisibility(View.VISIBLE);
		}
	}

	void start() {
		View plain = new View(a);
		plain.setBackgroundColor(WRONG);
		ImageView image = new ImageView(a);
		image.setScaleType(ImageView.ScaleType.FIT_XY);
		image.setImageBitmap(picture(WRONG));
		View[] v = {covered("cover-invisible"), covered("cover-gone"), covered("cover-faded-out"), covered("cover-moved-away"),
		            show("new-colour", plain), show("new-picture", image), show("new-text-colour", text(WRONG)), new View(a)};
		v[7].setBackgroundColor(OK);
		v[7].setVisibility(View.INVISIBLE);
		show("shown-later", v[7]);
		a.root.postDelayed(new Change(v, picture(OK)), 1500);
	}
}
