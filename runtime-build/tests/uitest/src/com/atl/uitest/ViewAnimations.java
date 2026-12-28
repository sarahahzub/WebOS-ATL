package com.atl.uitest;

import android.graphics.Color;
import android.os.SystemClock;
import android.util.Log;
import android.view.View;
import android.view.animation.AlphaAnimation;
import android.view.animation.Animation;
import android.view.animation.AnimationUtils;
import android.view.animation.RotateAnimation;
import android.view.animation.ScaleAnimation;
import android.view.animation.TranslateAnimation;

/* The animations of android.view.animation, each at its end (fillAfter), on the way, or taken away again. */
final class ViewAnimations {
	final MainActivity a;
	int x = -140;

	ViewAnimations(MainActivity a) { this.a = a; }

	/* the next place: a red square of 100 px (100 px of space below), the green view on it */
	View next(int color) {
		x += 160;
		a.root.addView(ViewEvents.color(a, false), a.at(x, 60, 100, 200));
		View v = new View(a);
		v.setBackgroundColor(color);
		a.root.addView(v, a.at(x, 60, 100, 100));
		return v;
	}

	void run(View v, Animation n) {
		n.setDuration(500);
		n.setFillAfter(true);
		v.startAnimation(n);
	}

	void check(String name, int y, int color) { a.tile(name, x, y, 100, 100, color); }

	void start() {
		run(next(Color.GREEN), new TranslateAnimation(0, 0, 0, 100));
		check("moved", 160, Color.GREEN);
		check("moved-away", 60, Color.RED);

		run(next(Color.GREEN), new TranslateAnimation(Animation.RELATIVE_TO_SELF, 0, Animation.RELATIVE_TO_SELF, 0,
		                                              Animation.RELATIVE_TO_SELF, 0, Animation.RELATIVE_TO_SELF, 1));
		check("moved-by-its-height", 160, Color.GREEN);

		run(next(Color.GREEN), new AlphaAnimation(1, 0));
		check("faded-out", 60, Color.RED);

		run(next(Color.GREEN), new ScaleAnimation(1, 1, 1, 2));
		check("stretched", 160, Color.GREEN);

		run(next(Color.GREEN), new RotateAnimation(0, 180, 50, 100)); /* about the middle of its lower edge */
		check("turned", 160, Color.GREEN);
		check("turned-away", 60, Color.RED);

		View v = next(Color.GREEN);
		Animation xml = AnimationUtils.loadAnimation(a, R.anim.aside);
		v.startAnimation(xml);
		x += 100;
		check("from-xml", 60, Color.GREEN);

		/* on the way: half gone, though the view was hidden */
		v = next(Color.GREEN);
		AlphaAnimation half = new AlphaAnimation(0.5f, 0.5f);
		half.setDuration(60000);
		v.startAnimation(half);
		final View gone = v;
		a.root.postDelayed(new Runnable() { /* it has a size by then */
			@Override public void run() { gone.setVisibility(View.GONE); }
		}, 1000);
		check("seen-until-the-end", 60, 0x7f7f00);

		v = next(Color.GREEN);
		run(v, new TranslateAnimation(0, 0, 0, 100));
		final View back = v;
		a.root.postDelayed(new Runnable() {
			@Override public void run() { back.clearAnimation(); }
		}, 1000);
		check("taken-away", 60, Color.GREEN);

		/* the listener hears of the start and, not before its time, of the end */
		v = next(Color.RED);
		final View told = v;
		final long t0 = SystemClock.uptimeMillis();
		Animation n = new AlphaAnimation(1, 1);
		n.setAnimationListener(new Animation.AnimationListener() {
			int starts, repeats;
			@Override public void onAnimationStart(Animation n) { starts++; }
			@Override public void onAnimationRepeat(Animation n) { repeats++; }
			@Override public void onAnimationEnd(Animation n) {
				long ms = SystemClock.uptimeMillis() - t0;
				Log.i(MainActivity.T, "animation: " + starts + " starts, " + repeats + " repeats, end after " + ms + " ms");
				if (starts == 1 && repeats == 1 && ms >= 1000)
					told.setBackgroundColor(Color.GREEN);
			}
		});
		n.setRepeatCount(1);
		n.setDuration(500);
		v.startAnimation(n);
		check("listener", 60, Color.GREEN);
		a.root.postDelayed(new MainActivity.Step(a, 99), 4000);
	}
}
