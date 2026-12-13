package com.atl.keytest;

import android.app.Activity;
import android.graphics.Color;
import android.os.Bundle;
import android.os.SystemClock;
import android.util.Log;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.util.HashSet;

/** keytest: logs every key and pointer event an app can see, at the Activity and inside its own views, one "KT ..." line
 * each, so a script can check what the runtime delivers: Android key codes, DOWN/UP pairs with one downTime, event times
 * on the uptimeMillis clock, repeat counts, FLAG_LONG_PRESS and FLAG_CANCELED, source and device, touch mode, clicks and
 * long clicks (button B4 is long-clickable), focus moves, hover, wheel and touch. Nothing is consumed: every event goes
 * on to the framework, as in a normal app. */
public class MainActivity extends Activity {
	static final String T = "KeyTest";
	final HashSet<Integer> devices = new HashSet<>();
	TextView status;

	static void log(String s) {
		Log.i(T, s);
		System.out.println("KT " + s);
	}

	String keyLine(KeyEvent e) {
		long now = SystemClock.uptimeMillis();
		return String.format("a=%d code=%d name=%s scan=%d rep=%d flags=0x%x src=0x%x dev=%d down=%d evt=%d now=%d lag=%d uni=%d meta=0x%x touch=%b focus=%s",
				e.getAction(), e.getKeyCode(), KeyEvent.keyCodeToString(e.getKeyCode()), e.getScanCode(), e.getRepeatCount(), e.getFlags(),
				e.getSource(), e.getDeviceId(), e.getDownTime(), e.getEventTime(), now, now - e.getEventTime(), e.getUnicodeChar(),
				e.getMetaState(), touch(), name(getCurrentFocus()));
	}

	boolean touch() {
		View d = getWindow() == null ? null : getWindow().peekDecorView();
		return d != null && d.isInTouchMode();
	}

	static String name(View v) {
		if (v == null)
			return "null";
		Object t = v.getTag();
		return t != null ? t.toString() : v.getClass().getSimpleName();
	}

	void device(int id) {
		if (!devices.add(id))
			return;
		InputDevice d = InputDevice.getDevice(id);
		log("device id=" + id + (d == null ? " null" : String.format(" name=%s sources=0x%x keyboardType=%d hasDpad=%b",
				d.getName(), d.getSources(), d.getKeyboardType(), d.hasKeys(KeyEvent.KEYCODE_DPAD_CENTER)[0])));
	}

	class TestButton extends Button {
		TestButton(final String tag) {
			super(MainActivity.this);
			setTag(tag);
			setText(tag);
			setTextSize(22);
			setFocusable(true);
			setOnClickListener(new View.OnClickListener() {
				public void onClick(View v) { log("click " + tag); status.setText("click " + tag); }
			});
			setOnFocusChangeListener(new View.OnFocusChangeListener() {
				public void onFocusChange(View v, boolean has) { if (has) log("focus " + tag); }
			});
			setOnHoverListener(new View.OnHoverListener() {
				public boolean onHover(View v, MotionEvent e) {
					log("hover " + tag + " act=" + e.getActionMasked() + " src=0x" + Integer.toHexString(e.getSource()));
					return false;
				}
			});
		}

		@Override
		public boolean dispatchKeyEvent(KeyEvent e) {
			log("vkey " + getTag() + " " + keyLine(e));
			return super.dispatchKeyEvent(e);
		}
	}

	@Override
	protected void onCreate(Bundle b) {
		super.onCreate(b);
		LinearLayout root = new LinearLayout(this);
		root.setOrientation(LinearLayout.VERTICAL);
		root.setGravity(Gravity.CENTER);
		root.setBackgroundColor(Color.rgb(20, 24, 32));
		status = new TextView(this);
		status.setTextSize(24);
		status.setTextColor(Color.WHITE);
		status.setText("KeyTest");
		root.addView(status);
		for (int r = 0; r < 3; r++) {
			LinearLayout row = new LinearLayout(this);
			row.setGravity(Gravity.CENTER);
			for (int c = 0; c < 3; c++) {
				int i = r * 3 + c;
				TestButton bt = new TestButton("B" + i);
				if (i == 4) {
					bt.setText("B4 (long)");
					bt.setOnLongClickListener(new View.OnLongClickListener() {
						public boolean onLongClick(View v) { log("longclick B4"); status.setText("long click B4"); return true; }
					});
				}
				row.addView(bt, new LinearLayout.LayoutParams(360, 140));
			}
			root.addView(row);
		}
		setContentView(root);
		log(String.format("READY sdk=%d maxKeyCode=%d touch=%b uptime=%d", android.os.Build.VERSION.SDK_INT, KeyEvent.getMaxKeyCode(),
				touch(), SystemClock.uptimeMillis()));
	}

	@Override
	public boolean dispatchKeyEvent(KeyEvent e) {
		device(e.getDeviceId());
		log("key " + keyLine(e));
		return super.dispatchKeyEvent(e);
	}

	@Override
	public boolean onKeyDown(int code, KeyEvent e) {
		log("onKeyDown code=" + code + " rep=" + e.getRepeatCount() + " tracking=" + e.isTracking());
		return super.onKeyDown(code, e);
	}

	@Override
	public boolean onKeyUp(int code, KeyEvent e) {
		log("onKeyUp code=" + code + " tracking=" + e.isTracking() + " canceled=" + e.isCanceled());
		return super.onKeyUp(code, e);
	}

	@Override
	public boolean onKeyLongPress(int code, KeyEvent e) {
		log("onKeyLongPress code=" + code);
		return super.onKeyLongPress(code, e);
	}

	@Override
	public void onBackPressed() {
		log("onBackPressed (kept open)");
	}

	@Override
	public boolean dispatchGenericMotionEvent(MotionEvent e) {
		log(String.format("gmotion act=%d src=0x%x x=%.0f y=%.0f vs=%.2f hs=%.2f", e.getActionMasked(), e.getSource(), e.getX(), e.getY(),
				e.getAxisValue(MotionEvent.AXIS_VSCROLL), e.getAxisValue(MotionEvent.AXIS_HSCROLL)));
		return super.dispatchGenericMotionEvent(e);
	}

	@Override
	public boolean dispatchTouchEvent(MotionEvent e) {
		log(String.format("touch act=%d src=0x%x tool=%d btn=%d x=%.0f y=%.0f", e.getActionMasked(), e.getSource(), e.getToolType(0),
				e.getButtonState(), e.getX(), e.getY()));
		return super.dispatchTouchEvent(e);
	}
}
