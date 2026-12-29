package com.atl.uitest;

import android.app.Dialog;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;

/* A full-window dialog shown before the activity's first frame, as Compose apps do with an update notice. It must get
 * the size of the screen, not that of a window that has not been laid out yet. */
final class EarlyDialog {
	static final int W = 1920, H = 1080, S = 200;

	static FrameLayout show(MainActivity a) {
		Dialog d = new Dialog(a);
		FrameLayout f = new FrameLayout(a);
		add(a, f, 0, 0, 12, 0xff123456); /* the marker */
		add(a, f, W - S, H - S, S, Color.GREEN);
		add(a, f, (W - S) / 2, (H - S) / 2, S, Color.BLUE);
		d.setContentView(f);
		d.getWindow().setBackgroundDrawable(new ColorDrawable(0));
		d.getWindow().setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT);
		a.tile("dialog-middle", (W - S) / 2, (H - S) / 2, S, S, Color.BLUE);
		a.tile("dialog-bottom-right", W - S, H - S, S, S, Color.GREEN);
		d.show();
		return f;
	}

	/* The activity and a dialog of the same size draw in turns: each must keep its own picture. */
	static void showOverChanges(final MainActivity a) {
		final View behind = add(a, a.root, 200, 200, S, Color.RED);
		add(a, a.root, 200, 600, S, Color.MAGENTA);
		final FrameLayout f = show(a);
		final View late = add(a, f, 600, 200, S, Color.RED);
		/* the dialog dims what is behind it by 60 %, as its theme says */
		a.tile("activity-changed-behind-dialog", 200, 200, S, S, 0xff006600);
		a.tile("activity-behind-dialog", 200, 600, S, S, 0xff660066);
		a.tile("dialog-changed", 600, 200, S, S, Color.YELLOW);
		f.postDelayed(new Paint(late, Color.YELLOW), 3000);
		f.postDelayed(new Paint(behind, Color.GREEN), 3500);
	}

	static final class Paint implements Runnable {
		final View v; final int color;
		Paint(View v, int color) { this.v = v; this.color = color; }
		@Override public void run() { v.setBackgroundColor(color); }
	}

	private static View add(MainActivity a, FrameLayout parent, int x, int y, int size, int color) {
		View v = new View(a);
		v.setBackgroundColor(color);
		parent.addView(v, a.at(x, y, size, size));
		return v;
	}
}
