package com.atl.uitest;

import android.app.Activity;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.LayerDrawable;
import android.os.Bundle;
import android.os.Handler;
import android.util.Log;
import android.view.View;
import android.widget.FrameLayout;

/* Screen test: each case paints a known colour at a known place; the harness checks the screenshot. */
public class MainActivity extends Activity {
	static final String T = "UITEST";

	/* a ViewGroup that overrides draw(), as RecyclerView does */
	public static class DrawGroup extends FrameLayout {
		public DrawGroup(android.content.Context c) { super(c); }
		@Override public void draw(Canvas c) { super.draw(c); }
		public void order(boolean on) { setChildrenDrawingOrderEnabled(on); }
		@Override protected int getChildDrawingOrder(int n, int i) { return i; }
	}

	/* RecyclerView's drawing overrides (draw, onDraw, drawChild) and leanback BaseGridView's constructor flags */
	public static class RvGroup extends FrameLayout {
		final int mode;
		public RvGroup(android.content.Context c, int mode) {
			super(c);
			this.mode = mode;
			if ((mode & 8) != 0) { setChildrenDrawingOrderEnabled(true); setWillNotDraw(true); }
		}
		@Override public void draw(Canvas c) { super.draw(c); }
		@Override public void onDraw(Canvas c) { if ((mode & 2) != 0) super.onDraw(c); }
		@Override protected boolean drawChild(Canvas c, View v, long t) { return super.drawChild(c, v, t); }
		@Override protected int getChildDrawingOrder(int n, int i) { return i; }
	}

	/* a headless platform Fragment, as leanback's BackgroundManager adds */
	public static class Probe extends android.app.Fragment {}


	/* leanback BackgroundManager's TranslucentLayerDrawable: transparent layers, draw() paints wrappers */
	public static class WrapLayer extends LayerDrawable {
		Drawable wrapped; int alpha = 255;
		public WrapLayer(Drawable[] l) { super(l); }
		@Override public void draw(Canvas c) {
			if (wrapped != null) { wrapped.setBounds(getBounds()); wrapped.setAlpha(alpha); wrapped.draw(c); }
			else super.draw(c);
		}
	}

	FrameLayout root;
	DrawGroup g2, g6, g7; View v3, v4, v8, v9; WrapLayer w4, w5; Probe probe;

	public static class Step implements Runnable {
		final MainActivity a; final int n;
		Step(MainActivity a, int n) { this.a = a; this.n = n; }
		public void run() {
			switch (n) {
				case 2: a.g2.setBackgroundColor(0xff00cc66); break;
				case 3: a.v3.setBackgroundColor(0xff3366ff); break;
				case 4: a.w4.wrapped = new ColorDrawable(0xffcc0000); a.w4.invalidateSelf(); break;
				case 5: a.w5.wrapped = new ColorDrawable(0xff334455); a.w5.invalidateSelf(); break;
				case 6: a.g6.setBackgroundColor(0xffff5014); break;
				case 7: a.g7.setBackgroundColor(0xff9933cc); break;
				case 8: a.v8.setBackgroundColor(a.probe.isResumed() ? 0xff00ff00 : 0xffff0000);
					Log.i(T, "probe fragment added=" + a.probe.isAdded() + " resumed=" + a.probe.isResumed()); break;
				case 9: { LayerDrawable l = new LayerDrawable(new Drawable[] {new ColorDrawable(0)});
					a.v9.setBackgroundColor(l.getAlpha() == 255 ? 0xff00ff00 : 0xffff0000);
					Log.i(T, "LayerDrawable.getAlpha=" + l.getAlpha()); break; }
				case 10: { int[] cols = {0xffaa5500, 0xff55aa00, 0xff0055aa, 0xffaa0055};
					for (int k = 0; k < 4; k++) a.rv[k].setBackgroundColor(cols[k]); break; }
				case 14:
					a.holderA.removeView(a.mv1); a.holderB.addView(a.mv1, new FrameLayout.LayoutParams(300, 200));
					a.root.removeView(a.mv2); a.root.addView(a.mv2, a.at(640, 600, 300, 200));
					a.root.removeView(a.mv3); a.mv3.setBackgroundColor(0xffaa7711); a.root.addView(a.mv3, a.at(960, 600, 300, 200));
					a.root.removeView(a.mv4); a.root.addView(a.mv4, a.at(1280, 600, 300, 200));
					Log.i(T, "moved"); break;
				case 18: {
					a.l19.setDrawableByLayerId(2, new ColorDrawable(0xff3366cc));
					a.l19.invalidateSelf(); a.v19.invalidate();
					Drawable sel = a.getResources().getDrawable(R.drawable.uitest_selector);
					sel.setBounds(0, 0, 300, 180);
					android.graphics.Rect r = sel.getBounds();
					a.v20.setBackgroundColor(r.width() == 300 && r.height() == 180 ? 0xff22aa44 : 0xffcc0000);
					Log.i(T, "selector bounds after setBounds(0,0,300,180): " + r);
					break; }
				default: Log.i(T, "READY");
			}
		}
	}

	FrameLayout.LayoutParams at(int x, int y, int w, int h) {
		FrameLayout.LayoutParams p = new FrameLayout.LayoutParams(w, h);
		p.leftMargin = x; p.topMargin = y; return p;
	}

	void tile(String name, int x, int y, int w, int h, int expect) {
		Log.i(T, "TILE " + name + " " + (x + w / 2) + " " + (y + h / 2) + " " + String.format("%06x", expect & 0xffffff));
	}

	@Override protected void onCreate(Bundle b) {
		super.onCreate(b);
		root = new FrameLayout(this);
		setContentView(root);
		final Handler h = new Handler();
		if ("bgm".equals(System.getenv("UITEST_CASE"))) {
			/* leanback's BackgroundManager on the window: the content stays transparent, the colour fills the window */
			View mk0 = new View(this); mk0.setBackgroundColor(0xff123456); root.addView(mk0, at(0, 0, 12, 12));
			tile("leanback-backgroundmanager", 0, 400, 1920, 400, 0x334455);
			new Bgm(this).attach();
			if ("1".equals(System.getenv("UITEST_TRANSPARENT"))) {
				/* VLC's main layout: a full-window group with a transparent colour background over the window's */
				root.setBackgroundColor(0x00000000);
				Log.i(T, "content root has a transparent colour background");
			}
			h.postDelayed(new Step(this, 99), 3500);
			return;
		}
		/* marker: the content's top-left corner, found in the screenshot by the harness */
		View mk = new View(this); mk.setBackgroundColor(0xff123456); root.addView(mk, at(0, 0, 12, 12));

		if ("spinners".equals(System.getenv("UITEST_CASE"))) {
			Spinners.start(this);
			h.postDelayed(new Step(this, 99), 1500);
			return;
		}
		if ("focusframe".equals(System.getenv("UITEST_CASE"))) {
			FocusFrame host = new FocusFrame(this);
			root.addView(host, at(0, 40, 300, 300));
			tile("focus-after-draw", 0, 40, 300, 300, 0x22cc66);
			host.requestFocus();
			android.view.Choreographer.getInstance().postFrameCallbackDelayed(host, 3000);
			return;
		}

		if ("earlydialog".equals(System.getenv("UITEST_CASE"))) {
			root.removeAllViews(); /* the marker is the dialog's */
			EarlyDialog.show(this);
			h.postDelayed(new Step(this, 99), 1500);
			return;
		}
		if ("dialogbuffers".equals(System.getenv("UITEST_CASE"))) {
			root.removeAllViews();
			EarlyDialog.showOverChanges(this);
			h.postDelayed(new Step(this, 99), 4500);
			return;
		}
		if ("transforms".equals(System.getenv("UITEST_CASE"))) {
			new Transforms(this).start();
			return;
		}
		if ("textlook".equals(System.getenv("UITEST_CASE"))) {
			new TextLook(this).start();
			h.postDelayed(new Step(this, 99), 1500);
			return;
		}
		if ("viewanimations".equals(System.getenv("UITEST_CASE"))) {
			new ViewAnimations(this).start();
			return;
		}
		if ("drawables".equals(System.getenv("UITEST_CASE"))) {
			new Drawables(this).start();
			return;
		}
		if ("seen".equals(System.getenv("UITEST_CASE"))) {
			new Seen(this).start();
			return;
		}
		if ("dialogfocus".equals(System.getenv("UITEST_CASE"))) {
			new DialogFocus(this).start();
			return;
		}
		if ("memory".equals(System.getenv("UITEST_CASE"))) {
			new Memory(this).start();
			return;
		}
		if ("bars".equals(System.getenv("UITEST_CASE"))) {
			new Bars(this).start();
			return;
		}
		if ("textstate".equals(System.getenv("UITEST_CASE"))) {
			new TextState(this).start();
			return;
		}
		if ("calls".equals(System.getenv("UITEST_CASE"))) {
			new Calls(this).start();
			return;
		}
		if ("pictures".equals(System.getenv("UITEST_CASE"))) {
			new Pictures(this).start();
			return;
		}
		if ("clips".equals(System.getenv("UITEST_CASE"))) {
			new Clips(this).start();
			return;
		}
		if ("hiddenviews".equals(System.getenv("UITEST_CASE"))) {
			new HiddenViews(this).start();
			return;
		}
		if ("reusedbitmap".equals(System.getenv("UITEST_CASE"))) {
			new ReusedBitmap(this).start();
			h.postDelayed(new Step(this, 99), 1500);
			return;
		}
		if ("pixelbuffer".equals(System.getenv("UITEST_CASE"))) {
			new PixelBuffer(this).start();
			h.postDelayed(new Step(this, 99), 1500);
			return;
		}
		if ("refilledbitmap".equals(System.getenv("UITEST_CASE"))) {
			RefilledBitmap.start(this, h, new Step(this, 99));
			return;
		}
		if ("animations".equals(System.getenv("UITEST_CASE"))) {
			new Animations(this).start();
			return;
		}
		if ("layers".equals(System.getenv("UITEST_CASE"))) {
			new Layers(this).start();
			h.postDelayed(new Step(this, 99), 1500);
			return;
		}
		if ("recordedviews".equals(System.getenv("UITEST_CASE"))) {
			new RecordedViews(this).start();
			h.postDelayed(new Step(this, 99), 3000);
			return;
		}
		if ("appfont".equals(System.getenv("UITEST_CASE"))) {
			AppFont.start(this);
			h.postDelayed(new Step(this, 99), 1500);
			return;
		}
		if ("viewevents".equals(System.getenv("UITEST_CASE"))) {
			ViewEvents.start(this);
			h.postDelayed(new Step(this, 99), 1500);
			return;
		}
		if ("typeface".equals(System.getenv("UITEST_CASE"))) {
			new Bold(this).start();
			h.postDelayed(new Step(this, 99), 1500);
			return;
		}
		if ("text".equals(System.getenv("UITEST_CASE"))) {
			new Text(this).start();
			h.postDelayed(new Step(this, 99), 1500);
			return;
		}
		if ("recordedsurface".equals(System.getenv("UITEST_CASE"))) {
			new RecordedSurface(this).start(h);
			return;
		}
		if ("recordedopengl".equals(System.getenv("UITEST_CASE"))) {
			new RecordedSurface(this).startOpenGl(h);
			return;
		}
		if ("growingopengl".equals(System.getenv("UITEST_CASE"))) {
			new GrowingOpenGl(this).start(h);
			return;
		}

		/* 1: setBackgroundColor on a draw()-overriding group before it is attached */
		DrawGroup g1 = new DrawGroup(this); g1.setBackgroundColor(0xffff6600);
		root.addView(g1, at(0, 40, 300, 300)); tile("group-bg-before-attach", 0, 40, 300, 300, 0xff6600);

		/* 2: the same, set after layout (leanback HeadersSupportFragment.onViewCreated) */
		g2 = new DrawGroup(this);
		root.addView(g2, at(320, 40, 300, 300)); tile("group-bg-after-attach", 320, 40, 300, 300, 0x00cc66);
		h.postDelayed(new Step(this, 2), 500);

		/* 3: a plain View, colour set after layout */
		v3 = new View(this);
		root.addView(v3, at(640, 40, 300, 300)); tile("view-bg-after-attach", 640, 40, 300, 300, 0x3366ff);
		h.postDelayed(new Step(this, 3), 500);

		/* 4: a LayerDrawable subclass drawing its own wrapped drawable, on a child view */
		final View v4 = new View(this);
		w4 = new WrapLayer(new Drawable[] {new ColorDrawable(0), new ColorDrawable(0)});
		v4.setBackground(w4);
		root.addView(v4, at(960, 40, 300, 300)); tile("layer-subclass-child", 960, 40, 300, 300, 0xcc0000);
		h.postDelayed(new Step(this, 4), 500);

		/* 5: the same on the window's decor view (BackgroundManager.attach(window)); the content is transparent
		 * below y=400, so the decor's background shows there */
		w5 = new WrapLayer(new Drawable[] {new ColorDrawable(0), new ColorDrawable(0)});
		getWindow().getDecorView().setBackground(w5);
		tile("layer-subclass-decor", 0, 600, 1920, 400, 0x334455);
		h.postDelayed(new Step(this, 5), 500);

		/* 6: a plain colour on the decor view, set later (BackgroundManager.setColor without a layer) */
		/* (checked in a second activity run: ATL_UITEST_DECOR_COLOR) */

		/* 6: a draw()-overriding group with its own child drawing order (leanback's VerticalGridView), colour set later */
		g6 = new DrawGroup(this); g6.order(true); g6.addView(new View(this), new FrameLayout.LayoutParams(10, 10));
		root.addView(g6, at(1280, 40, 300, 300)); tile("group-drawing-order-bg", 1280, 40, 300, 300, 0xff5014);
		h.postDelayed(new Step(this, 6), 500);

		/* 7: setWillNotDraw(true) then a background (Android draws it: a background clears WILL_NOT_DRAW) */
		g7 = new DrawGroup(this); g7.setWillNotDraw(true);
		root.addView(g7, at(1600, 40, 300, 300)); tile("willnotdraw-then-bg", 1600, 40, 300, 300, 0x9933cc);
		h.postDelayed(new Step(this, 7), 500);

		/* 8: a headless platform Fragment is resumed with its activity (green), else red */
		probe = new Probe(); getFragmentManager().beginTransaction().add(probe, "probe").commit();
		v8 = new View(this); root.addView(v8, at(0, 360, 300, 200)); tile("platform-fragment-resumed", 0, 360, 300, 200, 0x00ff00);
		h.postDelayed(new Step(this, 8), 1500);

		/* 9: a new LayerDrawable's alpha is 255 (green), else red */
		v9 = new View(this); root.addView(v9, at(320, 360, 300, 200)); tile("layerdrawable-alpha-255", 320, 360, 300, 200, 0x00ff00);
		h.postDelayed(new Step(this, 9), 500);

		/* 10-13: RecyclerView-like groups (mode bits: 2 onDraw calls super, 8 leanback flags), colour set later */
		int[] modes = {2, 0, 10, 8};
		int[] cols = {0xffaa5500, 0xff55aa00, 0xff0055aa, 0xffaa0055};
		for (int k = 0; k < 4; k++) {
			RvGroup g = new RvGroup(this, modes[k]);
			View ch = new View(this); ch.setBackgroundColor(0xffffffff);
			g.addView(ch, new FrameLayout.LayoutParams(20, 20));
			root.addView(g, at(640 + k * 320, 360, 300, 200));
			tile("rv-draw-ondraw-drawchild-mode" + modes[k], 640 + k * 320, 360, 300, 200, cols[k] & 0xffffff);
			rv[k] = g;
		}
		h.postDelayed(new Step(this, 10), 500);

		/* 14: a coloured group moved to another parent after it was shown (fragments re-add their views) */
		mv1 = new DrawGroup(this); mv1.setBackgroundColor(0xff11aa77);
		holderA = new FrameLayout(this); holderB = new FrameLayout(this);
		root.addView(holderA, at(0, 600, 300, 200)); root.addView(holderB, at(320, 600, 300, 200));
		holderA.addView(mv1, new FrameLayout.LayoutParams(300, 200));
		tile("moved-to-another-parent", 320, 600, 300, 200, 0x11aa77);
		/* 15: removed and added back to the same parent */
		mv2 = new DrawGroup(this); mv2.setBackgroundColor(0xff7711aa);
		root.addView(mv2, at(640, 600, 300, 200));
		tile("removed-and-readded", 640, 600, 300, 200, 0x7711aa);
		/* 16: a plain View moved, colour set while it was detached */
		mv3 = new View(this);
		root.addView(mv3, at(960, 600, 300, 200));
		tile("colour-set-while-detached", 960, 600, 300, 200, 0xaa7711);
		/* 17: a layer subclass background on a view that is removed and re-added */
		mv4 = new View(this);
		WrapLayer w = new WrapLayer(new Drawable[] {new ColorDrawable(0), new ColorDrawable(0)}); w.wrapped = new ColorDrawable(0xff2288cc);
		mv4.setBackground(w);
		root.addView(mv4, at(1280, 600, 300, 200));
		tile("layer-bg-removed-and-readded", 1280, 600, 300, 200, 0x2288cc);
		h.postDelayed(new Step(this, 14), 800);

		/* 18: leanback grids (VerticalGridView/HorizontalGridView) turn on a child drawing order and hold several
		 * children: the group's own colour must still be drawn under them (VLC's TV menu column) */
		DrawGroup g18 = new DrawGroup(this); g18.order(true);
		for (int k = 0; k < 3; k++) {
			View c = new View(this); c.setBackgroundColor(0xffffffff);
			FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(30, 30); lp.leftMargin = k * 40;
			g18.addView(c, lp);
		}
		g18.setBackgroundColor(0xff5599dd);
		root.addView(g18, at(0, 850, 300, 180)); tile("ordered-group-several-children", 0, 850, 300, 180, 0x5599dd);

		/* 19: a layer list whose layer is a selector (the theme's windowBackground), replaced after it was shown:
		 * the new layer takes the old layer's bounds (leanback BackgroundManager; VLC's TV home background) */
		v19 = new View(this);
		l19 = new LayerDrawable(new Drawable[] {new ColorDrawable(0), getResources().getDrawable(R.drawable.uitest_selector)});
		l19.setId(0, 1); l19.setId(1, 2);
		v19.setBackground(l19);
		root.addView(v19, at(320, 850, 300, 180)); tile("selector-layer-replaced", 320, 850, 300, 180, 0x3366cc);

		/* 20: a selector's own bounds (getBounds) after setBounds, read back by a layer copy */
		v20 = new View(this);
		root.addView(v20, at(1280, 850, 300, 180)); tile("selector-getbounds", 1280, 850, 300, 180, 0x22aa44);
		h.postDelayed(new Step(this, 18), 700);

		/* 21: the only focusable view gets the focus when the screen opens, with no key pressed (Android TV is not in
		 * touch mode: the window focuses its first focusable view; apps load a screen's content on that focus) */
		View v21 = new View(this); v21.setFocusable(true); v21.setBackgroundColor(0xffcc2222);
		v21.setOnFocusChangeListener(new FocusProbe());
		root.addView(v21, at(960, 850, 300, 180)); tile("first-focus-without-keys", 960, 850, 300, 180, 0x22cc66);
		h.postDelayed(new Step(this, 99), 2500);
	}
	/* a named class: d8 8.2.2 mis-handles some anonymous ones */
	static class FocusProbe implements View.OnFocusChangeListener {
		public void onFocusChange(View v, boolean has) {
			v.setBackgroundColor(has ? 0xff22cc66 : 0xffcc2222);
		}
	}
	RvGroup[] rv = new RvGroup[4];
	DrawGroup mv1, mv2; View mv3, mv4; FrameLayout holderA, holderB;
	View v19, v20; LayerDrawable l19;
}
