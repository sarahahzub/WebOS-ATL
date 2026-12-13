package com.atl.oktest;

import android.app.Activity;
import android.graphics.Color;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.ImageButton;

/* A held OK on a focused button: Android clicks it once, on the key-up. ATL's GtkButton clicked again on every
 * key repeat (a player's play/pause toggled 89 times while the TV repeated a stuck OK). */
public class MainActivity extends Activity {
	static int clicks;

	static class Counter implements View.OnClickListener {
		public void onClick(View v) {
			clicks++;
			Log.i("OKTEST", "click " + clicks);
			System.out.println("OKTEST click " + clicks);
		}
	}

	static class Done implements Runnable {
		public void run() {
			System.out.println("OKTEST DONE clicks=" + clicks);
		}
	}

	@Override
	protected void onCreate(Bundle b) {
		super.onCreate(b);
		FrameLayout root = new FrameLayout(this);
		ImageButton button = new ImageButton(this);
		button.setBackgroundColor(Color.RED);
		button.setFocusable(true);
		button.setOnClickListener(new Counter());
		root.addView(button, new FrameLayout.LayoutParams(300, 200));
		setContentView(root);
		button.requestFocus();
		new Handler(Looper.getMainLooper()).postDelayed(new Done(), 12000);
	}
}
