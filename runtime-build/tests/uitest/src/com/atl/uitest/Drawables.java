package com.atl.uitest;

import android.animation.TimeInterpolator;
import android.animation.ValueAnimator;
import android.graphics.Color;
import android.graphics.drawable.Animatable;
import android.graphics.drawable.Animatable2;
import android.graphics.drawable.AnimatedVectorDrawable;
import android.graphics.drawable.Drawable;
import android.view.View;
import android.widget.ImageView;

/* Drawables with levels, frames and animated parts, from XML; and what animators make of colours and of swinging over. */
final class Drawables implements Runnable {
	static final int NONE = 0xff303030; // what shows next to a picture that fills half of its view
	final MainActivity a;
	int x = -140;

	Drawables(MainActivity a) { this.a = a; }

	Drawable show(int id) {
		x += 160;
		ImageView v = new ImageView(a);
		v.setBackgroundColor(NONE);
		v.setScaleType(ImageView.ScaleType.FIT_XY);
		Drawable d = a.getResources().getDrawable(id, a.getTheme());
		v.setImageDrawable(d);
		a.root.addView(v, a.at(x, 60, 100, 100));
		return d;
	}

	void halves(String name, int left, int right) {
		a.tile(name + "-left", x + 25, 110, 0, 0, left);
		a.tile(name + "-right", x + 75, 110, 0, 0, right);
	}

	private Drawable moving[];

	void start() {
		show(R.drawable.levels).setLevel(3);
		halves("level-list", Color.GREEN, Color.GREEN);
		show(R.drawable.clipped).setLevel(5000);
		halves("clip-level", Color.GREEN, NONE);
		show(R.drawable.turned).setLevel(10000);
		halves("rotate-level", NONE, Color.GREEN);
		moving = new Drawable[4];
		moving[0] = show(R.drawable.frames);
		halves("frames", Color.GREEN, Color.GREEN);
		moving[1] = show(R.drawable.animated_colour);
		halves("vector-colour", Color.BLUE, NONE);
		moving[2] = show(R.drawable.animated_morph);
		halves("vector-morph", NONE, Color.GREEN);
		moving[3] = show(R.drawable.animated_way);
		halves("vector-way", NONE, Color.GREEN);
		/* another one of the same file has not moved */
		show(R.drawable.animated_way);
		halves("vector-other", Color.GREEN, NONE);

		TimeInterpolator over = new TimeInterpolator() {
			@Override public float getInterpolation(float t) { return 1.5f; }
		};
		ValueAnimator f = ValueAnimator.ofFloat(0, 1);
		f.setInterpolator(over);
		f.setCurrentFraction(0.5f);
		ValueAnimator c = ValueAnimator.ofArgb(Color.RED, Color.GREEN);
		c.setInterpolator(new android.view.animation.LinearInterpolator());
		c.setCurrentFraction(0.5f);
		final int half = (Integer)c.getAnimatedValue();
		android.util.Log.i("uitest", "over " + f.getAnimatedValue() + ", half " + Integer.toHexString(half));
		ups = new boolean[] {(Float)f.getAnimatedValue() == 1.5f, half == 0xffbaba00};
		a.root.postDelayed(this, 500);
	}

	private boolean[] ups;
	private boolean started, ended;

	@Override public void run() {
		if (moving != null) {
			((AnimatedVectorDrawable)moving[3]).registerAnimationCallback(new Animatable2.AnimationCallback() {
				@Override public void onAnimationStart(Drawable d) { started = true; }
				@Override public void onAnimationEnd(Drawable d) { ended = true; }
			});
			for (Drawable d : moving)
				((Animatable)d).start();
			moving = null;
			a.root.postDelayed(this, 2500);
			return;
		}
		String[] names = {"swings-over", "half-way-colour", "animation-callback"};
		boolean[] ok = {ups[0], ups[1], started && ended};
		for (int i = 0; i < 3; i++) {
			View v = new View(a);
			v.setBackgroundColor(ok[i] ? Color.GREEN : Color.RED);
			a.root.addView(v, a.at(20 + 160 * i, 200, 100, 100));
			a.tile(names[i], 20 + 160 * i, 200, 100, 100, Color.GREEN);
		}
		a.root.postDelayed(new MainActivity.Step(a, 99), 500);
	}
}
