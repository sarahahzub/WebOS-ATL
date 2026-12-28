package com.atl.uitest;

import android.app.Dialog;
import android.graphics.Color;
import android.view.View;
import android.widget.FrameLayout;

/* The frame around the focused view is seen in a dialog too, after it was around a view of the window below; and a dialog does not
 * darken that window when the app says so. */
final class DialogFocus implements Runnable {
	final MainActivity a;
	private View inside;

	DialogFocus(MainActivity a) { this.a = a; }

	View focusable(FrameLayout parent, int x, int y) {
		View v = new View(a);
		v.setBackgroundColor(Color.BLUE);
		v.setFocusable(true);
		v.setFocusableInTouchMode(true);
		parent.addView(v, a.at(x, y, 200, 100));
		v.requestFocus();
		return v;
	}

	void start() {
		focusable(a.root, 20, 60);
		a.root.postDelayed(this, 2000);
	}

	@Override public void run() {
		if (inside == null) {
			Dialog d = new Dialog(a);
			FrameLayout content = new FrameLayout(a);
			content.setBackgroundColor(Color.GRAY);
			View size = new View(a);
			content.addView(size, a.at(0, 0, 600, 400));
			inside = focusable(content, 200, 150);
			d.setContentView(content);
			d.show();
			android.view.WindowManager.LayoutParams lp = d.getWindow().getAttributes();
			if ((lp.flags & android.view.WindowManager.LayoutParams.FLAG_DIM_BEHIND) == 0 || lp.dimAmount < 0.3f || lp.dimAmount > 0.8f)
				inside.setBackgroundColor(Color.RED); /* a dialog dims unless told otherwise */
			d.getWindow().clearFlags(android.view.WindowManager.LayoutParams.FLAG_DIM_BEHIND);
			inside.requestFocus();
			a.root.postDelayed(this, 2000);
			return;
		}
		int[] at = new int[2];
		inside.getLocationOnScreen(at);
		int[] root = new int[2];
		a.root.getLocationOnScreen(root);
		at[0] -= root[0];
		at[1] -= root[1];
		a.tile("frame-in-a-dialog", at[0] + 100, at[1] + 2, 0, 0, 0xfff2f2ff);
		a.tile("view-in-a-dialog", at[0] + 100, at[1] + 50, 0, 0, Color.BLUE);
		a.tile("behind-a-dialog-without-dimming", 120, 110, 0, 0, Color.BLUE);
		a.root.postDelayed(new MainActivity.Step(a, 99), 500);
	}
}
