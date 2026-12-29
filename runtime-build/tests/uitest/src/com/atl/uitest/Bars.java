package com.atl.uitest;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.drawable.ClipDrawable;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.util.AttributeSet;
import android.view.Gravity;
import android.view.View;
import android.widget.ProgressBar;
import android.widget.SeekBar;

/* Progress bars and sliders in the app's colours: tints, and the colours of their own drawables. */
final class Bars {
	final MainActivity a;

	Bars(MainActivity a) { this.a = a; }

	/* as Material's indicators: the drawable is always one of its own kind, or none while the constructor runs */
	public static class Own extends ProgressBar {
		public Own(Context c, AttributeSet s) {
			super(c, s);
			setProgressDrawable(new ClipDrawable(new ColorDrawable(Color.RED), Gravity.LEFT, ClipDrawable.HORIZONTAL));
		}
		@Override public ClipDrawable getProgressDrawable() { return (ClipDrawable)super.getProgressDrawable(); }
		@Override public void setProgress(int p) {
			super.setProgress(p);
			if (getProgressDrawable() != null)
				getProgressDrawable().setLevel(p);
		}
	}

	ProgressBar bar(ProgressBar b, int y) {
		a.root.addView(b, a.at(100, y, 600, 40));
		b.setMax(200);
		b.setProgress(100);
		return b;
	}

	void middle(String name, int x, int y, int color) { a.tile(name, x, y, 0, 0, color); }

	/* GTK's bars are a few pixels high, in the middle of the view */
	void start() {
		ProgressBar b = bar(new ProgressBar(a), 100);
		b.setProgressTintList(ColorStateList.valueOf(Color.RED));
		b.setProgressBackgroundTintList(ColorStateList.valueOf(Color.BLUE));

		GradientDrawable track = new GradientDrawable();
		track.setColor(Color.GREEN);
		LayerDrawable own = new LayerDrawable(new Drawable[] {track, new ClipDrawable(new ColorDrawable(Color.MAGENTA), Gravity.LEFT, ClipDrawable.HORIZONTAL)});
		own.setId(0, android.R.id.background);
		own.setId(1, android.R.id.progress);
		bar(new ProgressBar(a), 200).setProgressDrawable(own);

		ProgressBar x = (ProgressBar)a.getLayoutInflater().inflate(R.layout.bar, a.root, false);
		a.root.addView(x, a.at(100, 400, 600, 40));
		middle("layout-bar", 250, 420, Color.YELLOW);
		middle("layout-track", 550, 420, Color.CYAN);

		boolean made = false;
		try {
			made = ((ProgressBar)a.getLayoutInflater().inflate(R.layout.own_bar, a.root, false)).getProgress() == 30;
		} catch (RuntimeException e) {
			e.printStackTrace();
		}
		View ok = new View(a);
		ok.setBackgroundColor(made ? Color.GREEN : Color.RED);
		a.root.addView(ok, a.at(800, 100, 40, 40));
		middle("own-kind-of-bar", 820, 120, Color.GREEN);

		SeekBar s = (SeekBar)bar(new SeekBar(a), 300);
		s.setProgressTintList(ColorStateList.valueOf(Color.RED));
		s.setThumbTintList(ColorStateList.valueOf(Color.GREEN));
		middle("tint-bar", 250, 120, Color.RED);
		middle("tint-track", 550, 120, Color.BLUE);
		middle("drawable-bar", 250, 220, Color.MAGENTA);
		middle("drawable-track", 550, 220, Color.GREEN);
		middle("slider-bar", 250, 320, Color.RED);
		middle("slider-thumb", 400, 320, Color.GREEN);
		a.root.postDelayed(new MainActivity.Step(a, 99), 1500);
	}
}
