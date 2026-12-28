package com.atl.uitest;

import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Outline;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.drawable.GradientDrawable;
import android.view.View;
import android.view.ViewOutlineProvider;
import android.widget.FrameLayout;
import android.widget.TextView;

/* Rounded corners: views cut off at their outline or clip bounds, and shadows behind text and shapes. */
final class Clips extends FrameLayout {
	final MainActivity a;

	Clips(MainActivity a) {
		super(a);
		this.a = a;
	}

	void expect(String name, int x, int y, int color) { a.tile(name, x, y + 40, 0, 0, color); }

	/* a group with something red all over it */
	FrameLayout card(int x, int y) {
		FrameLayout g = new FrameLayout(a);
		View all = new View(a);
		all.setBackgroundColor(Color.RED);
		g.addView(all, new FrameLayout.LayoutParams(200, 200));
		addView(g, a.at(x, y, 200, 200));
		return g;
	}

	void start() {
		a.root.addView(this, a.at(0, 40, 1200, 560));
		setBackgroundColor(Color.WHITE);

		GradientDrawable round = new GradientDrawable();
		round.setCornerRadius(60);
		FrameLayout g = card(20, 20);
		g.setBackground(round);
		g.setClipToOutline(true);
		expect("background-corner", 26, 26, Color.WHITE);
		expect("background-middle", 120, 120, Color.RED);
		expect("background-edge", 120, 24, Color.RED);

		g = card(260, 20);
		g.setOutlineProvider(new ViewOutlineProvider() {
			@Override public void getOutline(View v, Outline o) { o.setOval(0, 0, v.getWidth(), v.getHeight()); }
		});
		g.setClipToOutline(true);
		expect("own-outline-corner", 280, 40, Color.WHITE);
		expect("own-outline-edge", 264, 120, Color.RED);

		g = card(500, 20);
		g.setBackground(round);
		expect("not-clipped", 506, 26, Color.RED);

		g = card(740, 20);
		g.setClipBounds(new Rect(50, 0, 200, 150));
		expect("bounds-left", 780, 100, Color.WHITE);
		expect("bounds-below", 850, 190, Color.WHITE);
		expect("bounds-inside", 800, 160, Color.RED);

		final FrameLayout off = card(980, 20);
		off.setBackground(round);
		off.setClipToOutline(true);
		postDelayed(new Runnable() {
			@Override public void run() { off.setClipToOutline(false); }
		}, 500);
		expect("clip-taken-off", 986, 26, Color.RED);

		addView(new Shadow(a), a.at(20, 260, 400, 200));
		if ("1".equals(System.getenv("ATL_SKIA")))
			expect("shape-shadow", 220, 360, Color.GREEN);
		expect("shape", 70, 310, Color.BLUE);

		TextView t = new TextView(a);
		t.setText("\u2588\u2588"); /* full blocks */
		t.setTextSize(40);
		t.setTextColor(Color.BLUE);
		t.setShadowLayer(1, 0, 100, Color.GREEN);
		addView(t, a.at(500, 260, 400, 250));
		expect("text", 540, 300, Color.BLUE);
		expect("text-shadow", 540, 400, Color.GREEN);
		postDelayed(new MainActivity.Step(a, 99), 1500);
	}

	static final class Shadow extends View {
		Shadow(MainActivity a) { super(a); }
		@Override protected void onDraw(Canvas c) {
			Paint p = new Paint();
			p.setColor(Color.BLUE);
			p.setShadowLayer(4, 150, 50, Color.GREEN);
			c.drawRect(20, 20, 120, 100, p);
		}
	}
}
