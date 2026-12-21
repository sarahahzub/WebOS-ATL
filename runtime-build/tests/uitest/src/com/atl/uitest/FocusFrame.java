package com.atl.uitest;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Rect;
import android.os.SystemClock;
import android.util.Log;
import android.view.Choreographer;
import android.view.KeyEvent;
import android.view.View;

/** A single key-handling view places a new focus target during its next draw. */
final class FocusFrame extends View implements Choreographer.FrameCallback {
	private boolean opened, placed;
	private int result = 0xffcc2222;

	FocusFrame(Context context) {
		super(context);
		setFocusable(true);
	}

	@Override public boolean onKeyDown(int code, KeyEvent event) {
		return super.onKeyDown(code, event);
	}

	@Override public void getFocusedRect(Rect out) {
		out.set(0, placed ? 100 : 0, 300, placed ? 200 : 100);
	}

	@Override protected void onDraw(Canvas canvas) {
		placed = opened;
		canvas.drawColor(result);
	}

	@Override public void doFrame(long timeNanos) {
		if (!opened) {
			opened = true;
			invalidate();
			Choreographer.getInstance().postFrameCallback(this);
			// Force the next callback to be overdue before the event loop resumes.
			SystemClock.sleep(35);
			return;
		}
		if (isFocused() && placed)
			result = 0xff22cc66;
		invalidate();
		Log.i(MainActivity.T, "READY focused=" + isFocused() + " placed=" + placed);
	}
}
