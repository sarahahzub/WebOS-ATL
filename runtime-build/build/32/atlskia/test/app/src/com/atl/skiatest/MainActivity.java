package com.atl.skiatest;

import android.app.Activity;
import android.graphics.Color;
import android.os.Bundle;
import android.view.Gravity;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.TextView;

public class MainActivity extends Activity {
	@Override
	protected void onCreate(Bundle b) {
		super.onCreate(b);
		FrameLayout root = new FrameLayout(this);
		root.setBackgroundColor(Color.rgb(235, 235, 235));
		root.addView(new TestView(this), new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
		// a normal widget on top of the custom drawing: GTK draws it, it has to stay above what Skia drew
		TextView tv = new TextView(this);
		tv.setText("TextView above the canvas");
		tv.setTextSize(22);
		tv.setTextColor(Color.BLACK);
		tv.setBackgroundColor(Color.argb(160, 255, 255, 0));
		FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		lp.gravity = Gravity.BOTTOM | Gravity.RIGHT;
		lp.rightMargin = 40;
		lp.bottomMargin = 40;
		root.addView(tv, lp);
		setContentView(root);
	}
}
