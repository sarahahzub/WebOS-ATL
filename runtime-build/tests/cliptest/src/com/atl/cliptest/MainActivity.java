package com.atl.cliptest;

import android.app.Activity;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.os.Bundle;
import android.view.View;

/* A view that clips without save() first, the way Android allows: the blue square is drawn before the clip and must
 * stay on screen, the red square after it and must be cut to the clip. Without GskCanvas.atlEndDraw the push stayed
 * on GTK's state stack, gtk_snapshot_to_node() warned "Too many gtk_snapshot_push() calls" and kept only the clip's
 * content, so the blue square vanished. */
public class MainActivity extends Activity {
	static class ClipView extends View {
		private final Paint paint = new Paint();

		ClipView(Context context) {
			super(context);
			setBackgroundColor(Color.WHITE);
		}

		@Override
		protected void onDraw(Canvas canvas) {
			/* one clip, nothing saved: the blue square must stay */
			paint.setColor(Color.BLUE);
			canvas.drawRect(20, 20, 220, 220, paint);
			canvas.clipRect(0, 0, 1900, 1000); /* wide, so the squares below still have room */
			paint.setColor(Color.RED);
			canvas.drawRect(300, 20, 500, 220, paint);

			/* and the deep case: a clip before each square, as a list of clipping items leaves them */
			int[] colors = {Color.GREEN, Color.YELLOW, Color.MAGENTA, Color.CYAN};
			for (int i = 0; i < colors.length; i++) {
				canvas.clipRect(0, 300, 1900, 1000); /* every clip wide enough for all the squares */
				paint.setColor(colors[i]);
				canvas.drawRect(20 + i * 250, 320, 220 + i * 250, 520, paint);
			}
			android.util.Log.i("ClipTest", "drawn: blue, clipped red, and 4 squares each after a clip");
		}
	}

	@Override
	protected void onCreate(Bundle state) {
		super.onCreate(state);
		/* what image libraries size their caches from: Fresco gives 4 MB below 32, 6 MB below 64, a quarter above */
		android.app.ActivityManager am = (android.app.ActivityManager)getSystemService(Context.ACTIVITY_SERVICE);
		android.app.ActivityManager.MemoryInfo mi = new android.app.ActivityManager.MemoryInfo();
		am.getMemoryInfo(mi);
		int mc = am.getMemoryClass();
		int fresco = mc * 1048576 < (32 << 20) ? 4 : (mc * 1048576 < (64 << 20) ? 6 : mc / 4);
		android.util.Log.i("ClipTest", "memoryClass=" + mc + "MB large=" + am.getLargeMemoryClass()
		    + "MB totalMem=" + (mi.totalMem >> 20) + "MB availMem=" + (mi.availMem >> 20)
		    + "MB lowRam=" + am.isLowRamDevice() + " maxHeap=" + (Runtime.getRuntime().maxMemory() >> 20)
		    + "MB -> Fresco bitmap cache " + fresco + "MB");
		setContentView(new ClipView(this));
	}
}
