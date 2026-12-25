package com.atl.uitest;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.util.Log;
import android.view.Choreographer;
import android.view.View;
import android.widget.FrameLayout;

/* Views that go on asking for frames while they are hidden, as a loading animation does. The window must not be drawn
 * for them, and they must show their latest content once they are visible again. */
final class HiddenViews extends FrameLayout implements Choreographer.FrameCallback {
	static final int HIDE = 40, CHANGE = 70, SHOW = 130;

	static final class Tile extends View {
		int color = Color.RED;
		Tile(Context c) { super(c); }
		@Override protected void onDraw(Canvas c) { c.drawColor(color); }
	}

	final MainActivity a;
	final Tile gone, inGone, invisible, frames;
	final FrameLayout parent;
	int frame, draws;

	HiddenViews(MainActivity a) {
		super(a);
		this.a = a;
		gone = new Tile(a);
		inGone = new Tile(a);
		invisible = new Tile(a);
		frames = new Tile(a);
		parent = new FrameLayout(a);
	}

	void start() {
		a.root.addView(this, a.at(0, 40, 1200, 200));
		addView(gone, a.at(0, 0, 200, 200));
		addView(parent, a.at(240, 0, 200, 200));
		parent.addView(inGone, new FrameLayout.LayoutParams(200, 200));
		addView(invisible, a.at(480, 0, 200, 200));
		addView(frames, a.at(720, 0, 200, 200));
		a.tile("gone-view-latest-content", 0, 40, 200, 200, Color.GREEN);
		a.tile("gone-parent-latest-content", 240, 40, 200, 200, Color.GREEN);
		a.tile("invisible-view-latest-content", 480, 40, 200, 200, Color.GREEN);
		a.tile("no-frames-for-hidden-views", 720, 40, 200, 200, Color.GREEN);
		Choreographer.getInstance().postFrameCallback(this);
	}

	@Override protected void dispatchDraw(Canvas c) {
		draws++;
		super.dispatchDraw(c);
	}

	void show(boolean on) {
		gone.setVisibility(on ? VISIBLE : GONE);
		parent.setVisibility(on ? VISIBLE : GONE);
		invisible.setVisibility(on ? VISIBLE : INVISIBLE);
	}

	@Override public void doFrame(long time) {
		frame++;
		if (frame == HIDE)
			show(false);
		if (frame == CHANGE) {
			gone.color = inGone.color = invisible.color = Color.GREEN;
			draws = 0;
		}
		if (frame < SHOW) {
			gone.invalidate();
			inGone.invalidate();
			invisible.invalidate();
			Choreographer.getInstance().postFrameCallback(this);
			return;
		}
		int count = draws;
		show(true);
		frames.color = count <= 5 ? Color.GREEN : Color.RED;
		frames.invalidate();
		Log.i(MainActivity.T, "window drawn " + count + " times in " + (SHOW - CHANGE) + " frames with hidden views");
		postDelayed(new MainActivity.Step(a, 99), 500);
	}
}
