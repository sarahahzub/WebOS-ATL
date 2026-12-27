package com.atl.frametest;

import android.app.Activity;
import android.content.Context;
import android.graphics.*;
import android.os.*;
import android.view.*;

/* What a Compose app does while one title scrolls: about 33 MB of objects that live, an animation callback per frame that
 * leaves WORK KB of small objects behind, and a view that moves. The runtime's AtlFrames lines tell what it cost. */
public class MainActivity extends Activity {
	static final int LIVE = 33 << 10, SECONDS = 24;
	static Object[] live;
	static final int WORK = 200;

	class Mover extends View implements Choreographer.FrameCallback {
		final Paint paint = new Paint();
		final long end = SystemClock.uptimeMillis() + SECONDS * 1000;
		int frames, draws;
		long x;
		Object[] garbage;

		Mover(Context c) {
			super(c);
			paint.setColor(0xff40a0ff);
		}

		public void doFrame(long nanos) {
			garbage = null;
			Object[] g = new Object[WORK * 16];
			for (int i = 0; i < g.length; i++)
				g[i] = new byte[48];
			garbage = g;
			frames++;
			x = nanos / 5000000 % 600; /* 200 px a second */
			invalidate();
			if (SystemClock.uptimeMillis() < end)
				Choreographer.getInstance().postFrameCallback(this);
			else
				postDelayed(new Runnable() { public void run() { layerChange(); } }, 500); /* its last frame is drawn */
		}

		/* what Compose does when only a layer's transparency or place changed: the view must be drawn again */
		void layerChange() {
			final int before = draws;
			getParent().onDescendantInvalidated(this, this);
			postDelayed(new Runnable() { public void run() {
				System.out.println("FT layer change drawn " + (draws > before));
				System.out.println("FT END " + frames);
			} }, 500);
		}

		protected void onDraw(Canvas canvas) {
			draws++;
			canvas.drawRect(x, 20, x + 200, 60, paint);
		}
	}

	/* what Compose asks a layer before each frame: false and it records the layer again (android.view.RenderNode is hidden) */
	static boolean layerKept() throws Exception {
		Class<?> c = Class.forName("android.view.RenderNode");
		Object node = c.getMethod("create", String.class, View.class).invoke(null, "layer", null);
		java.lang.reflect.Method valid = c.getMethod("isValid");
		boolean before = (Boolean)valid.invoke(node);
		Object canvas = c.getMethod("start", int.class, int.class).invoke(node, 10, 10);
		for (java.lang.reflect.Method m : c.getMethods())
			if (m.getName().equals("end"))
				m.invoke(node, canvas);
		return !before && (Boolean)valid.invoke(node);
	}

	protected void onCreate(Bundle b) {
		super.onCreate(b);
		try {
			System.out.println("FT layer kept " + layerKept());
		} catch (Exception e) {
			e.printStackTrace();
		}
		live = new Object[LIVE * 16];
		for (int i = 0; i < live.length; i++)
			live[i] = new byte[48];
		Mover m = new Mover(this);
		setContentView(m, new ViewGroup.LayoutParams(800, 80));
		Choreographer.getInstance().postFrameCallback(m);
	}
}
