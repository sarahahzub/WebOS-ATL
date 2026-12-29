package com.atl.uitest;

import android.widget.Spinner;

/* A drop-down list with a background from its layout, as AppCompat's have from their style, and one set later. */
final class Spinners {
	static void start(MainActivity a) {
		a.root.addView(a.getLayoutInflater().inflate(R.layout.spinner, a.root, false), a.at(100, 100, 400, 100));
		a.tile("background-from-layout", 120, 120, 0, 0, 0xff00cc66);
		Spinner s = new Spinner(a);
		s.setBackgroundColor(0xff3366ff);
		a.root.addView(s, a.at(100, 300, 400, 100));
		a.tile("background-set-later", 120, 320, 0, 0, 0xff3366ff);
	}
}
