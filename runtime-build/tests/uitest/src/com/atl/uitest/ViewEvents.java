package com.atl.uitest;

import android.graphics.Color;
import android.view.View;
import android.widget.ImageView;
import android.widget.Space;
import android.widget.TextView;

/* What Android tells an app about its views: a tile is green once the event came. */
final class ViewEvents {
	static View color(MainActivity a, boolean ok) {
		View v = new View(a);
		v.setBackgroundColor(ok ? Color.GREEN : Color.RED);
		return v;
	}

	static final class Laid implements View.OnLayoutChangeListener {
		final View tile;
		Laid(View tile) { this.tile = tile; }
		@Override public void onLayoutChange(View v, int l, int t, int r, int b, int ol, int ot, int or, int ob) {
			if (r - l == 50 && b - t == 50 && or == ol)
				tile.setBackgroundColor(Color.GREEN);
		}
	}

	static final class Attached implements View.OnAttachStateChangeListener {
		final View tile;
		Attached(View tile) { this.tile = tile; }
		@Override public void onViewAttachedToWindow(View v) { tile.setBackgroundColor(Color.GREEN); }
		@Override public void onViewDetachedFromWindow(View v) {}
	}

	static void start(MainActivity a) {
		String[] names = {"layout-listener-imageview", "layout-listener-textview", "first-attach-listener", "second-attach-listener",
		                  "space-takes-its-minimum", "overlay-view-has-a-parent", "has-click-listener"};
		View[] tiles = new View[names.length];
		ImageView image = new ImageView(a);
		TextView text = new TextView(a);
		for (int i = 0; i < names.length; i++) {
			boolean ok = false;
			if (i == 4) {
				Space s = new Space(a);
				s.measure(View.MeasureSpec.makeMeasureSpec(500, View.MeasureSpec.AT_MOST), View.MeasureSpec.makeMeasureSpec(500, View.MeasureSpec.AT_MOST));
				ok = s.getMeasuredWidth() == 0 && s.getMeasuredHeight() == 0;
			} else if (i == 5) {
				View v = new View(a);
				a.root.getOverlay().add(v);
				ok = v.getParent() instanceof View;
				a.root.getOverlay().remove(v);
				ok &= v.getParent() == null;
			} else if (i == 6) {
				View v = new View(a);
				ok = !v.hasOnClickListeners();
				v.setOnClickListener(new Nothing());
				ok &= v.hasOnClickListeners();
			}
			tiles[i] = color(a, ok);
			a.root.addView(tiles[i], a.at(i * 140, 40, 120, 120));
			a.tile(names[i], i * 140, 40, 120, 120, Color.GREEN);
		}
		image.addOnLayoutChangeListener(new Laid(tiles[0]));
		text.addOnLayoutChangeListener(new Laid(tiles[1]));
		image.addOnAttachStateChangeListener(new Attached(tiles[2]));
		image.addOnAttachStateChangeListener(new Attached(tiles[3]));
		a.root.addView(image, a.at(0, 200, 50, 50));
		a.root.addView(text, a.at(100, 200, 50, 50));
	}

	static final class Nothing implements View.OnClickListener {
		@Override public void onClick(View v) {}
	}
}
