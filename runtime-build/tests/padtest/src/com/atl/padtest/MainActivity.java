package com.atl.padtest;

import android.app.Activity;
import android.app.AlertDialog;
import android.hardware.input.InputManager;
import android.os.Bundle;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import java.util.Locale;

/** padtest: game controllers. Prints "PT ..." for the InputDevices, hotplug, keys, sticks and clicks. BUTTON_START
 * switches between using the pad (a game) and leaving it to the system (an app that only knows the D-pad). */
public class MainActivity extends Activity implements InputManager.InputDeviceListener {
	static void log(String s) { System.out.println("PT " + s); }
	boolean game, copied, pushed;

	static void describe(int id) {
		InputDevice d = InputDevice.getDevice(id);
		if (d == null) { log("device " + id + " null"); return; }
		StringBuilder b = new StringBuilder();
		if (id > 1)
			for (InputDevice.MotionRange r : d.getMotionRanges()) b.append(' ').append(MotionEvent.axisToString(r.getAxis())).append('[').append((int)r.getMin()).append("..").append((int)r.getMax()).append(']');
		boolean[] has = d.hasKeys(KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_C);
		log("device " + id + " " + d.getName() + String.format(Locale.US, " %04x:%04x src=%x A=%b C=%b vib=%b", d.getVendorId(), d.getProductId(), d.getSources(), has[0], has[1], d.getVibrator().hasVibrator()) + b);
	}

	protected void onCreate(Bundle s) {
		super.onCreate(s);
		LinearLayout l = new LinearLayout(this); l.setOrientation(1);
		for (int r = 0; r < 3; r++) {
			LinearLayout row = new LinearLayout(this);
			for (int c = 0; c < 3; c++) {
				final Button b = new Button(this); final String t = "" + (char)('a' + r) + (c + 1);
				b.setText(t);
				b.setOnClickListener(new View.OnClickListener() { public void onClick(View v) {
					log("click " + t); if (t.equals("b2")) for (int id : InputDevice.getDeviceIds()) if (id > 1) InputDevice.getDevice(id).getVibrator().vibrate(200);
					if (t.equals("c3")) new AlertDialog.Builder(MainActivity.this).setItems(new String[] {"i0", "i1"}, new android.content.DialogInterface.OnClickListener() { public void onClick(android.content.DialogInterface d, int w) { log("item " + w); } }).show();
				} });
				row.addView(b, new LinearLayout.LayoutParams(300, 120));
			}
			l.addView(row);
		}
		setContentView(l);
		for (int id : InputDevice.getDeviceIds()) describe(id);
		((InputManager)getSystemService(INPUT_SERVICE)).registerInputDeviceListener(this, null);
		log("READY");
	}
	public void onInputDeviceAdded(int id) { log("added " + id); describe(id); }
	public void onInputDeviceRemoved(int id) { log("removed " + id + " ids=" + InputDevice.getDeviceIds().length); describe(id); }
	public void onInputDeviceChanged(int id) {}
	public void onBackPressed() { log("back"); }

	public boolean dispatchKeyEvent(KeyEvent e) {
		log("key " + e.getAction() + " " + KeyEvent.keyCodeToString(e.getKeyCode()) + " dev=" + e.getDeviceId() + (e.getDevice() != null ? "" : "(null)") + " src=" + Integer.toHexString(e.getSource()) + " rep=" + e.getRepeatCount());
		if (e.getKeyCode() == KeyEvent.KEYCODE_BUTTON_START) { if (e.getAction() == 0) { game = !game; log("game " + game); } return true; }
		if (e.getKeyCode() == KeyEvent.KEYCODE_BUTTON_X && !game) {
			if (e.getAction() == 1) { android.widget.PopupMenu m = new android.widget.PopupMenu(this, getCurrentFocus()); for (int i = 0; i < 3; i++) m.getMenu().add(0, i, i, "m" + i);
				m.setOnMenuItemClickListener(new android.widget.PopupMenu.OnMenuItemClickListener() { public boolean onMenuItemClick(android.view.MenuItem i) { log("menu " + i.getItemId()); return true; } }); m.show(); }
			return true;
		}
		if (game && KeyEvent.isGamepadButton(e.getKeyCode())) return true;
		return super.dispatchKeyEvent(e);
	}
	public boolean onGenericMotionEvent(MotionEvent e) {
		if (e.getSource() != InputDevice.SOURCE_JOYSTICK) return false;
		MotionEvent c = MotionEvent.obtain(e); /* as engines do, for their own thread */
		if (game && !copied && e.getAxisValue(MotionEvent.AXIS_LTRIGGER) == 1) { copied = true; log("copy: dev=" + c.getDeviceId() + " LT=" + c.getAxisValue(MotionEvent.AXIS_LTRIGGER)); }
		if (game && pushed && e.getX() == 0) log("let go");
		pushed = e.getX() == 1;
		log(String.format(Locale.US, "axes dev=%d X=%.2f Y=%.2f Z=%.2f RZ=%.2f LT=%.2f RT=%.2f HX=%.0f HY=%.0f", e.getDeviceId(), e.getX(), e.getAxisValue(MotionEvent.AXIS_Y), e.getAxisValue(MotionEvent.AXIS_Z), e.getAxisValue(MotionEvent.AXIS_RZ),
			e.getAxisValue(MotionEvent.AXIS_LTRIGGER) + e.getAxisValue(MotionEvent.AXIS_BRAKE), e.getAxisValue(MotionEvent.AXIS_RTRIGGER) + e.getAxisValue(MotionEvent.AXIS_GAS), e.getAxisValue(MotionEvent.AXIS_HAT_X), e.getAxisValue(MotionEvent.AXIS_HAT_Y)));
		return game;
	}
}
