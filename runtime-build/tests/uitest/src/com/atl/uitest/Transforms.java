package com.atl.uitest;

import android.content.Context;
import android.graphics.Color;
import android.graphics.Matrix;
import android.view.View;
import android.widget.FrameLayout;

/* Views that are scaled and turned, as a TV app's card is when it gets the focus. */
final class Transforms extends FrameLayout {
	final MainActivity a;

	/* an app's own fields are not the framework's */
	static final class OwnFields extends View {
		float translationX = 300, translationY = 300, scaleX = 5, rotation = 45, pivotX = 90;
		int left = 700, top = 700;
		OwnFields(Context c) { super(c); }
	}

	Transforms(MainActivity a) {
		super(a);
		this.a = a;
	}

	View put(View v, int x, int y, int w, int h, int color) {
		v.setBackgroundColor(color);
		addView(v, a.at(x, y, w, h));
		return v;
	}

	/* the colour of the window's pixel x, y */
	void expect(String name, int x, int y, int color) { a.tile(name, x, y + 40, 0, 0, color); }

	void start() {
		a.root.addView(this, a.at(0, 40, 1200, 560));
		put(new View(a), 0, 0, 1200, 560, Color.BLUE);

		View v = put(new View(a), 100, 100, 100, 100, Color.GREEN);
		v.setScaleX(2);
		v.setScaleY(2);
		expect("scaled-up", 60, 60, Color.GREEN);
		expect("scaled-up-ends", 40, 40, Color.BLUE);

		v = put(new View(a), 300, 100, 100, 100, Color.RED);
		v.setScaleX(.5f);
		v.setScaleY(.5f);
		expect("scaled-down", 310, 110, Color.BLUE);
		expect("scaled-down-middle", 350, 150, Color.RED);

		v = put(new View(a), 450, 50, 50, 50, Color.GREEN);
		v.setPivotX(0);
		v.setPivotY(0);
		v.setScaleX(3);
		v.setScaleY(3);
		expect("pivot", 590, 190, Color.GREEN);

		put(new View(a), 650, 140, 200, 20, Color.GREEN).setRotation(90);
		expect("turned", 750, 60, Color.GREEN);
		expect("turned-away", 660, 150, Color.BLUE);

		v = put(new View(a), 950, 50, 100, 20, Color.GREEN); /* clockwise around its corner: down */
		v.setPivotX(0);
		v.setPivotY(0);
		v.setRotation(90);
		expect("turned-around-pivot", 940, 140, Color.GREEN);

		put(new View(a), 1080, 50, 100, 100, Color.RED).setRotationY(90);
		expect("on-its-edge", 1120, 100, Color.BLUE);

		put(new OwnFields(a), 50, 350, 100, 100, Color.GREEN);
		expect("own-fields", 60, 360, Color.GREEN);

		v = put(new View(a), 300, 350, 100, 100, Color.GREEN);
		v.animate().scaleX(2).translationYBy(50).setDuration(200);
		expect("animated", 260, 490, Color.GREEN);

		v = put(new View(a), 550, 350, 100, 100, Color.GREEN);
		View.ROTATION.set(v, 90f);
		v.setTranslationX(10);
		float[] p = {0, 0};
		v.layout(550, 350, 650, 450);
		Matrix m = v.getMatrix();
		m.mapPoints(p);
		if (Math.abs(p[0] - 110) > .01f || Math.abs(p[1]) > .01f)
			v.setBackgroundColor(Color.RED);
		expect("matrix", 610, 400, Color.GREEN);

		/* a view inside of a scaled one, and nothing left of it when it goes back */
		FrameLayout g = new FrameLayout(a);
		put(g, 800, 350, 100, 100, Color.BLUE);
		View in = new View(a);
		in.setBackgroundColor(Color.GREEN);
		g.addView(in, new FrameLayout.LayoutParams(20, 20));
		g.setScaleX(2);
		g.setScaleY(2);
		expect("inside-scaled", 780, 330, Color.GREEN);

		final View back = put(new View(a), 1000, 350, 100, 100, Color.RED);
		back.setScaleX(1.5f);
		postDelayed(new Runnable() {
			@Override public void run() { back.setScaleX(1); }
		}, 600);
		expect("scaled-back", 985, 400, Color.BLUE);
		postDelayed(new MainActivity.Step(a, 99), 1500);
	}
}
