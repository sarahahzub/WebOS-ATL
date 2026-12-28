package com.atl.uitest;

import android.graphics.Canvas;
import android.graphics.Color;
import android.view.View;
import android.widget.FrameLayout;

/* What a view hears about being seen, a view that asks for its next frame itself, and content over the content. */
final class Seen implements Runnable {
	final MainActivity a;
	private int step;
	private Listener inside;
	private FrameLayout around;
	private Counter counter;
	private String heardAtStart, heardHidden, heardShown;

	Seen(MainActivity a) { this.a = a; }

	static final class Listener extends View {
		String heard = "";
		Listener(MainActivity a) { super(a); }
		@Override public void onVisibilityAggregated(boolean isVisible) {
			super.onVisibilityAggregated(isVisible);
			heard += isVisible ? "+" : "-";
		}
		@Override protected void onWindowVisibilityChanged(int visibility) {
			super.onWindowVisibilityChanged(visibility);
			heard += visibility == VISIBLE ? "w" : "x";
		}
	}

	static final class Group extends FrameLayout {
		int changes;
		Group(MainActivity a) { super(a); }
		@Override protected void onVisibilityChanged(View changedView, int visibility) {
			super.onVisibilityChanged(changedView, visibility);
			changes++;
		}
	}

	/* draws ten frames, each asked for by the one before */
	static final class Counter extends View {
		int frames;
		Counter(MainActivity a) { super(a); }
		@Override protected void onDraw(Canvas c) {
			c.drawColor(++frames < 10 ? Color.RED : Color.GREEN);
			if (frames < 10)
				postInvalidateDelayed(30);
		}
	}

	void start() {
		around = new Group(a);
		inside = new Listener(a);
		around.addView(inside, new FrameLayout.LayoutParams(50, 50));
		a.root.addView(around, a.at(700, 400, 100, 100));
		counter = new Counter(a);
		a.root.addView(counter, a.at(20, 60, 100, 100));
		a.tile("next-frame-later", 20, 60, 100, 100, Color.GREEN);
		a.root.postDelayed(this, 1500);
	}

	private void result(String name, int x, boolean ok) {
		View v = new View(a);
		v.setBackgroundColor(ok ? Color.GREEN : Color.RED);
		a.root.addView(v, a.at(x, 60, 100, 100));
		a.tile(name, x, 60, 100, 100, Color.GREEN);
	}

	@Override public void run() {
		if (step++ == 0) {
			heardAtStart = inside.heard;
			inside.heard = "";
			around.setVisibility(View.INVISIBLE);
			heardHidden = inside.heard;
			inside.heard = "";
			around.setVisibility(View.VISIBLE);
			heardShown = inside.heard;
			inside.heard = "";
			a.root.removeView(around);
			a.root.postDelayed(this, 1500);
			return;
		}
		android.util.Log.i("uitest", "heard " + heardAtStart + " " + heardHidden + " " + heardShown + " " + inside.heard + ", group " + ((Group)around).changes);
		result("seen-at-start", 180, "w+".equals(heardAtStart));
		result("hidden-with-parent", 340, "-".equals(heardHidden) && "+".equals(heardShown));
		result("gone-from-window", 500, "x-".equals(inside.heard));
		result("group-hears", 660, ((Group)around).changes == 2);
		View over = new View(a);
		over.setBackgroundColor(Color.GREEN);
		a.addContentView(over, a.at(820, 60, 100, 100));
		a.tile("content-over-content", 820, 60, 100, 100, Color.GREEN);
		a.root.postDelayed(new MainActivity.Step(a, 99), 500);
	}
}
