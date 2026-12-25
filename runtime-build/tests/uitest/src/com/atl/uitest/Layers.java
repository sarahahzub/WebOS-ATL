package com.atl.uitest;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffColorFilter;
import android.graphics.PorterDuffXfermode;
import android.graphics.RenderNode;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.ImageView;

/** Views drawn into a RenderNode, and layers of their own (setUseCompositingLayer, View.setLayerType), as Compose uses them. */
final class Layers {
	private static final int OK = 0xff22cc66, WRONG = 0xffcc2222, W = 300, H = 200;
	private final MainActivity a;

	Layers(MainActivity a) { this.a = a; }

	private static Paint paint(int color, PorterDuff.Mode mode) {
		Paint p = new Paint();
		p.setColor(color);
		if (mode != null)
			p.setXfermode(new PorterDuffXfermode(mode));
		return p;
	}

	/** draws its children into a node */
	static final class Host extends FrameLayout {
		private final RenderNode node = new RenderNode("host");

		Host(Context context) {
			super(context);
			setBackgroundColor(WRONG);
		}

		@Override protected void dispatchDraw(Canvas canvas) {
			node.setPosition(0, 0, getWidth(), getHeight());
			super.dispatchDraw(node.beginRecording(getWidth(), getHeight()));
			node.endRecording();
			canvas.drawRenderNode(node);
		}
	}

	/** colours the view, then draws a node of half its height that has a layer */
	static final class Node extends View {
		private final RenderNode node = new RenderNode("layer");
		private final int below, content;
		private final Paint mask;

		Node(Context context, int below, int content, Paint layer, Paint mask) {
			super(context);
			this.below = below;
			this.content = content;
			this.mask = mask;
			node.setUseCompositingLayer(true, layer);
		}

		@Override protected void onDraw(Canvas canvas) {
			canvas.drawColor(below);
			node.setPosition(0, 0, W, H / 2);
			Canvas c = node.beginRecording(W, H / 2);
			c.drawRect(0, 0, W, H / 2, paint(content, null));
			if (mask != null)
				c.drawRect(0, 0, W, H / 2, mask);
			node.endRecording();
			canvas.drawRenderNode(node);
		}
	}

	/** a coloured view that clears its middle */
	static final class Hole extends View {
		private final boolean clear;

		Hole(Context context, boolean clear) {
			super(context);
			this.clear = clear;
		}

		@Override protected void onDraw(Canvas canvas) {
			canvas.drawColor(WRONG);
			if (clear)
				canvas.drawRect(50, 50, W - 50, H - 50, paint(0, PorterDuff.Mode.CLEAR));
		}
	}

	private void add(String name, View v, int x, int y, int w, int h) {
		a.root.addView(v, a.at(x, y, W, H));
		a.tile(name, x + (W - w) / 2, y + (H / 2 - h) / 2, w, h, OK);
	}

	void start() {
		Bitmap green = Bitmap.createBitmap(30, 20, Bitmap.Config.ARGB_8888);
		new Canvas(green).drawColor(OK);
		ImageView picture = new ImageView(a);
		picture.setScaleType(ImageView.ScaleType.FIT_XY);
		picture.setImageBitmap(green);
		Host one = new Host(a);
		one.addView(picture, new FrameLayout.LayoutParams(W, H));
		add("recorded-picture", one, 0, 40, 40, 40);

		/* a group in the group, its child away from the corner */
		View box = new View(a);
		box.setBackgroundColor(OK);
		FrameLayout inner = new FrameLayout(a);
		inner.addView(box, a.at(120, 20, 60, 60));
		Host two = new Host(a);
		two.addView(inner, new FrameLayout.LayoutParams(W, H));
		add("recorded-view-in-group", two, 340, 40, 40, 40);

		add("node-layer-mask", new Node(a, OK, WRONG, null, paint(0, PorterDuff.Mode.DST_IN)), 0, 280, 100, 40);
		Paint tint = new Paint();
		tint.setColorFilter(new PorterDuffColorFilter(OK, PorterDuff.Mode.SRC_IN));
		add("node-layer-paint", new Node(a, 0xff000000, WRONG, tint, null), 340, 280, 100, 40);
		Paint gone = new Paint();
		gone.setAlpha(0);
		add("node-layer-paint-alpha", new Node(a, OK, WRONG, gone, null), 680, 280, 100, 40);

		FrameLayout back = new FrameLayout(a);
		back.setBackgroundColor(OK);
		Hole hole = new Hole(a, true);
		hole.setLayerType(View.LAYER_TYPE_HARDWARE, null);
		back.addView(hole, new FrameLayout.LayoutParams(W, H));
		a.root.addView(back, a.at(0, 520, W, H));
		a.tile("view-layer-clear", 60, 580, W - 120, H - 120, OK);
		Hole tinted = new Hole(a, false);
		tinted.setLayerType(View.LAYER_TYPE_HARDWARE, tint);
		add("view-layer-paint", tinted, 340, 520, 100, 40);
	}
}
