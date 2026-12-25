package com.atl.uitest;

import android.animation.TimeAnimator;
import android.animation.ValueAnimator;
import android.os.Handler;
import android.view.View;

/** Animations that end themselves, are reversed or moved on while they run come to their end. */
final class Animations implements TimeAnimator.TimeListener, Runnable {
	private static final int OK = 0xff22cc66, WRONG = 0xffcc2222;
	private final MainActivity a;
	private final Handler h = new Handler();
	private final TimeAnimator clock = new TimeAnimator();
	private final ValueAnimator reversed = ValueAnimator.ofFloat(0, 1), moved = ValueAnimator.ofFloat(0, 1);
	private View clockTile, reversedTile, movedTile;
	private long total;

	Animations(MainActivity a) { this.a = a; }

	@Override public void onTimeUpdate(TimeAnimator animation, long totalTime, long deltaTime) {
		total = totalTime;
		if (totalTime >= 150)
			animation.end();
	}

	/** starts the animations once the window is up, then changes two of them while they run */
	@Override public void run() {
		if (!reversed.isStarted()) {
			clock.start();
			reversed.start();
			moved.start();
			h.postDelayed(this, 300);
			return;
		}
		reversed.reverse();
		moved.setCurrentPlayTime(3700);
		h.postDelayed(new Check(this), 1200);
	}

	static final class Check implements Runnable {
		private final Animations t;

		Check(Animations t) { this.t = t; }

		@Override public void run() {
			show(t.clockTile, t.total >= 150 && !t.clock.isRunning());
			show(t.reversedTile, (Float)t.reversed.getAnimatedValue() == 0 && !t.reversed.isRunning());
			show(t.movedTile, (Float)t.moved.getAnimatedValue() == 1 && !t.moved.isRunning());
			t.h.postDelayed(new MainActivity.Step(t.a, 99), 500);
		}
	}

	private static void show(View v, boolean ok) { v.setBackgroundColor(ok ? OK : WRONG); }

	private View tile(String name, int y) {
		View v = new View(a);
		show(v, false);
		a.root.addView(v, a.at(0, y, 300, 100));
		a.tile(name, 0, y, 300, 100, OK);
		return v;
	}

	void start() {
		clockTile = tile("animation-ends-itself", 40);
		reversedTile = tile("animation-reversed", 180);
		movedTile = tile("animation-moved-on", 320);
		clock.setTimeListener(this);
		reversed.setDuration(600);
		moved.setDuration(4000);
		h.postDelayed(this, 1000);
	}
}
