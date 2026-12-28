package com.atl.uitest;

import android.graphics.Color;
import android.util.Log;
import android.view.View;
import java.util.ArrayList;

/* What an app has let go of leaves its heap, though it then does nothing more. */
final class Memory implements Runnable {
	final MainActivity a;
	private ArrayList<byte[]> pages = new ArrayList<byte[]>();

	Memory(MainActivity a) { this.a = a; }

	static long used() { return Runtime.getRuntime().totalMemory() - Runtime.getRuntime().freeMemory(); }

	void start() {
		for (int i = 0; i < 100; i++)
			pages.add(new byte[600 * 1024]);
		Log.i("uitest", "heap with the pages: " + (used() >> 20) + " MB");
		a.root.postDelayed(this, 2000); /* until the collection that this has started is over: it must find them in use */
	}

	@Override public void run() {
		if (pages != null) {
			Log.i("uitest", "heap when let go: " + (used() >> 20) + " MB");
			pages = null;
			a.root.postDelayed(this, 14000);
			return;
		}
		long mb = used() >> 20;
		Log.i("uitest", "heap 14 s later: " + mb + " MB");
		View v = new View(a);
		v.setBackgroundColor(mb < 30 ? Color.GREEN : Color.RED);
		a.root.addView(v, a.at(20, 60, 100, 100));
		a.tile("heap-given-back", 20, 60, 100, 100, Color.GREEN);
		a.root.postDelayed(new MainActivity.Step(a, 99), 1000);
	}
}
