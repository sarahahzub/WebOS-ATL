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

	static void show(MainActivity a) {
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
	}

	private static View add(MainActivity a, FrameLayout parent, int x, int y, int size, int color) {
		View v = new View(a);
		v.setBackgroundColor(color);
		parent.addView(v, a.at(x, y, size, size));
		return v;
	}
}
