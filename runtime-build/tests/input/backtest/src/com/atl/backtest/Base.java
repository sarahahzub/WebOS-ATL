package com.atl.backtest;

import android.app.Activity;
import android.graphics.Color;
import android.os.Bundle;
import android.util.Log;
import android.view.Gravity;
import android.view.KeyEvent;
import android.widget.LinearLayout;
import android.widget.TextView;

/** an Activity that logs its lifecycle, its Back handling and the BACK key events it sees ("BT <name> ..." lines) */
public class Base extends Activity {
	LinearLayout root;

	static void log(String s) {
		Log.i("BackTest", s);
		System.out.println("BT " + s);
	}

	String n() {
		return getClass().getSimpleName().replace("Activity", "").replace("Main", "A");
	}

	@Override
	protected void onCreate(Bundle b) {
		super.onCreate(b);
		root = new LinearLayout(this);
		root.setOrientation(LinearLayout.VERTICAL);
		root.setGravity(Gravity.CENTER);
		root.setBackgroundColor(Color.rgb(24, 20, 32));
		TextView t = new TextView(this);
		t.setText("BackTest: activity " + n());
		t.setTextSize(28);
		t.setTextColor(Color.WHITE);
		root.addView(t);
		setContentView(root);
		log(n() + " onCreate");
	}

	@Override protected void onResume() { super.onResume(); log(n() + " onResume"); }
	@Override protected void onPause() { super.onPause(); log(n() + " onPause"); }
	@Override protected void onDestroy() { super.onDestroy(); log(n() + " onDestroy"); }

	@Override
	public boolean dispatchKeyEvent(KeyEvent e) {
		if (e.getKeyCode() == KeyEvent.KEYCODE_BACK)
			log(String.format("%s key BACK a=%d rep=%d down=%d evt=%d", n(), e.getAction(), e.getRepeatCount(), e.getDownTime(), e.getEventTime()));
		return super.dispatchKeyEvent(e);
	}

	@Override
	public void onBackPressed() {
		log(n() + " onBackPressed");
		super.onBackPressed();
	}

	@Override
	public void finish() {
		log(n() + " finish");
		super.finish();
	}
}
