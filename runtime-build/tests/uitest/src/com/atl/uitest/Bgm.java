package com.atl.uitest;
/* The window-background logic follows androidx.leanback BackgroundManager (Apache License 2.0), reduced to
 * platform classes so the test needs no library. */

import android.animation.Animator;
import android.animation.ValueAnimator;
import android.app.Activity;
import android.content.Context;
import android.content.res.Resources;
import android.content.res.TypedArray;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.PixelFormat;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.LayerDrawable;
import android.os.Handler;
import android.util.Log;
import android.view.View;

/* leanback 1.x BackgroundManager's window background, step by step as it does it (attach, then setColor), logged */
public class Bgm {
	static final String T = "UITEST";

	public static class Wrapper {
		int mAlpha = 255;
		final Drawable d;
		Wrapper(Drawable d) { this.d = d; }
	}

	public static class Empty extends BitmapDrawable {
		Empty(Resources r) { super(r, (Bitmap)null); }
	}

	public static class TLD extends LayerDrawable {
		int mAlpha = 255;
		boolean mSuspend;
		Wrapper[] mWrapper;
		int draws;
		TLD(Drawable[] d) {
			super(d);
			mWrapper = new Wrapper[d.length];
			for (int i = 0; i < d.length; i++)
				mWrapper[i] = new Wrapper(d[i]);
		}
		@Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
		@Override public void setAlpha(int a) { if (mAlpha != a) { mAlpha = a; invalidateSelf(); } }
		@Override public int getAlpha() { return mAlpha; }
		void setWrapperAlpha(int i, int a) { if (mWrapper[i] != null) { mWrapper[i].mAlpha = a; invalidateSelf(); } }
		Wrapper updateDrawable(int id, Drawable d) {
			super.setDrawableByLayerId(id, d);
			for (int i = 0; i < getNumberOfLayers(); i++)
				if (getId(i) == id) { mWrapper[i] = new Wrapper(d); invalidateSelf(); return mWrapper[i]; }
			return null;
		}
		void clearDrawable(int id, Context c) {
			for (int i = 0; i < getNumberOfLayers(); i++)
				if (getId(i) == id) {
					mWrapper[i] = null;
					if (!(getDrawable(i) instanceof Empty))
						super.setDrawableByLayerId(id, new Empty(c.getResources()));
					return;
				}
		}
		int index(int id) {
			for (int i = 0; i < getNumberOfLayers(); i++)
				if (getId(i) == id) return i;
			return -1;
		}
		@Override public void invalidateDrawable(Drawable d) { if (!mSuspend) super.invalidateDrawable(d); }
		@Override public void draw(Canvas canvas) {
			if (draws++ < 3)
				Log.i(T, "bgm draw #" + draws + " alpha=" + mAlpha + " bounds=" + getBounds() + " layers=" + describe());
			for (int i = 0; i < mWrapper.length; i++) {
				Wrapper w = mWrapper[i];
				Drawable d;
				if (w == null || (d = w.d) == null)
					continue;
				int alpha = d.getAlpha(), a = alpha, mult = 0;
				if (mAlpha < 255) { a = mAlpha * alpha; mult++; }
				if (w.mAlpha < 255) { a *= w.mAlpha; mult++; }
				if (mult == 0)
					d.draw(canvas);
				else {
					a = mult == 1 ? a / 255 : a / 65025;
					mSuspend = true;
					d.setAlpha(a);
					d.draw(canvas);
					d.setAlpha(alpha);
					mSuspend = false;
				}
			}
		}
		String describe() {
			StringBuilder b = new StringBuilder();
			for (int i = 0; i < mWrapper.length; i++) {
				Wrapper w = mWrapper[i];
				b.append(i).append(':');
				if (w == null) b.append("null ");
				else b.append(w.d == null ? "null" : w.d.getClass().getSimpleName() + "(a=" + w.d.getAlpha()
					+ (w.d instanceof ColorDrawable ? " #" + Integer.toHexString(((ColorDrawable)w.d).getColor()) : "")
					+ " bounds=" + w.d.getBounds() + ")").append(" wa=").append(w.mAlpha).append(' ');
			}
			return b.toString();
		}
	}

	public static class Step implements Runnable, ValueAnimator.AnimatorUpdateListener, Animator.AnimatorListener {
		final Bgm m; final int n;
		Step(Bgm m, int n) { this.m = m; this.n = n; }
		public void run() { if (n == 1) m.setColor(0xff334455); else Log.i(T, "bgm after: alpha=" + m.tld.mAlpha + " " + m.tld.describe()); }
		public void onAnimationUpdate(ValueAnimator va) { m.tld.setWrapperAlpha(m.inIdx, (Integer)va.getAnimatedValue()); }
		public void onAnimationStart(Animator a) {}
		public void onAnimationCancel(Animator a) {}
		public void onAnimationRepeat(Animator a) {}
		public void onAnimationEnd(Animator a) { m.tld.clearDrawable(R.id.background_imageout, m.a); Log.i(T, "bgm fade done"); }
	}

	final Activity a;
	TLD tld;
	int inIdx;

	Bgm(Activity a) { this.a = a; }

	void attach() {
		TypedArray ta = a.getTheme().obtainStyledAttributes(new int[] {android.R.attr.windowBackground});
		int themeId = ta.getResourceId(0, -1);
		ta.recycle();
		View decor = a.getWindow().getDecorView();
		Drawable old = decor.getBackground();
		Log.i(T, "bgm theme windowBackground id=0x" + Integer.toHexString(themeId) + "; decor background " + (old == null ? "null" : old.getClass().getName() + " alpha=" + old.getAlpha()));
		Drawable base = a.getDrawable(R.drawable.lb_background);
		Log.i(T, "bgm lb_background " + base.getClass().getName());
		LayerDrawable lb = (LayerDrawable)base.mutate();
		Drawable[] ds = new Drawable[lb.getNumberOfLayers()];
		for (int i = 0; i < ds.length; i++)
			ds[i] = lb.getDrawable(i);
		tld = new TLD(ds);
		for (int i = 0; i < ds.length; i++)
			tld.setId(i, lb.getId(i));
		inIdx = tld.index(R.id.background_imagein);
		Log.i(T, "bgm layers=" + ds.length + " ids=" + (ds.length > 0 ? Integer.toHexString(lb.getId(0)) : "-") + "," + (ds.length > 1 ? Integer.toHexString(lb.getId(1)) : "-") + " imagein index=" + inIdx);
		/* BackgroundHelper.setBackgroundPreservingAlpha */
		if (decor.getBackground() != null)
			tld.setAlpha(decor.getBackground().getAlpha());
		decor.setBackground(tld);
		/* updateImmediate with the theme's drawable (no colour set yet) */
		Drawable theme = themeId != -1 ? a.getDrawable(themeId) : null;
		Log.i(T, "bgm theme drawable " + (theme == null ? "null" : theme.getClass().getName() + " alpha=" + theme.getAlpha() + " constantState=" + (theme.getConstantState() != null)));
		tld.updateDrawable(R.id.background_imagein, theme != null ? theme : new Empty(a.getResources()));
		tld.clearDrawable(R.id.background_imageout, a);
		Log.i(T, "bgm attached: alpha=" + tld.mAlpha + " " + tld.describe());
		new Handler().postDelayed(new Step(this, 1), 1000);
		new Handler().postDelayed(new Step(this, 2), 2500);
	}

	void setColor(int c) {
		/* postChangeRunnable's gate */
		if (tld.getAlpha() < 255) {
			Log.i(T, "bgm setColor blocked: the layer drawable's alpha is " + tld.getAlpha() + " (leanback waits for 255)");
			return;
		}
		Wrapper in = tld.mWrapper[inIdx];
		if (in != null) {
			tld.clearDrawable(R.id.background_imagein, a);
			tld.updateDrawable(R.id.background_imageout, in.d);
		}
		tld.updateDrawable(R.id.background_imagein, new ColorDrawable(c));
		tld.setWrapperAlpha(inIdx, 0);
		ValueAnimator va = ValueAnimator.ofInt(0, 255);
		Step s = new Step(this, 3);
		va.addUpdateListener(s);
		va.addListener(s);
		va.setDuration(500);
		va.start();
		Log.i(T, "bgm setColor started");
	}
}
