package com.atl.laytest;

import android.app.Activity;
import android.content.Context;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.ImageButton;
import android.widget.LinearLayout;
import android.widget.TextView;

/* react-native-video's player controls and what the library does to them, step by step:
 *  - the bar is media3's LegacyPlayerControlView with exo_legacy_player_control_view: a centred row of previous,
 *    rewind, a play/pause slot (a FrameLayout with both buttons), fast-forward and next, each 71x52 dp;
 *  - its parent is a React Native view: requestLayout() stops there and the UI manager measures and places the
 *    player view itself;
 *  - at the first playback state change the library measures the play/pause slot at the whole player's size and
 *    lays it out (ReactExoplayerView.reLayout), a work-around of its own;
 *  - when OK shows the controls it measures the whole bar at the player's size again (reLayoutControls), and on
 *    Android that pass gives the slot its button size back: the play/pause button then fast-forward and next stand
 *    in the row;
 *  - previous and next are hidden the library's way (setImageAlpha(0)), as apps ask.
 * On 0.2.207 the slot kept the player's size: the pause button was outside the row and fast-forward and next were
 * pushed past the right edge (no pause or forward button). Checked while playing (the bar laid out after
 * the requests of the state changes) and after OK. The log ends with "laytest: PASS" or "laytest: FAIL". Colours: previous red, rewind yellow, play green, pause blue, fast-forward cyan, next magenta;
 * the screenshot should show yellow, blue and cyan in the middle of the row. */
public class MainActivity extends Activity {
	/* React Native's ReactViewGroup: requestLayout() ends here, children are measured and placed by the UI manager */
	static class RnGroup extends FrameLayout {
		RnGroup(Context c) {
			super(c);
		}

		@Override
		public void requestLayout() {
		}

		@Override
		protected void onMeasure(int w, int h) {
			setMeasuredDimension(MeasureSpec.getSize(w), MeasureSpec.getSize(h));
		}

		@Override
		protected void onLayout(boolean changed, int l, int t, int r, int b) {
		}
	}

	/* react-native-video's ExoPlayerView: a request measures and lays it out again at its own size, posted */
	static class PlayerView extends FrameLayout {
		private final Runnable measureAndLayout = new Runnable() {
			public void run() {
				measure(MeasureSpec.makeMeasureSpec(getWidth(), MeasureSpec.EXACTLY),
				        MeasureSpec.makeMeasureSpec(getHeight(), MeasureSpec.EXACTLY));
				layout(getLeft(), getTop(), getRight(), getBottom());
			}
		};

		PlayerView(Context c) {
			super(c);
			setBackgroundColor(0xff202830);
		}

		@Override
		public void requestLayout() {
			super.requestLayout();
			post(measureAndLayout);
		}
	}

	static String spec(int s) {
		int m = View.MeasureSpec.getMode(s);
		return (m == View.MeasureSpec.EXACTLY ? "EXACTLY " : m == View.MeasureSpec.AT_MOST ? "AT_MOST " : "UNSPECIFIED ") + View.MeasureSpec.getSize(s);
	}

	/* the slot and the row say when they are measured and laid out (for the log) */
	static class LogFrame extends FrameLayout {
		final String name;

		LogFrame(Context c, String name) {
			super(c);
			this.name = name;
		}

		@Override
		protected void onMeasure(int w, int h) {
			super.onMeasure(w, h);
			System.out.println("LT   " + name + ".onMeasure(" + spec(w) + ", " + spec(h) + ") = " + getMeasuredWidth() + "x" + getMeasuredHeight());
		}

		@Override
		protected void onLayout(boolean changed, int l, int t, int r, int b) {
			System.out.println("LT   " + name + ".onLayout(" + l + "," + t + " " + (r - l) + "x" + (b - t) + ")");
			super.onLayout(changed, l, t, r, b);
		}
	}

	static class LogRow extends LinearLayout {
		final String name;

		LogRow(Context c, String name) {
			super(c);
			this.name = name;
		}

		@Override
		protected void onMeasure(int w, int h) {
			super.onMeasure(w, h);
			System.out.println("LT   " + name + ".onMeasure(" + spec(w) + ", " + spec(h) + ") = " + getMeasuredWidth() + "x" + getMeasuredHeight());
		}

		@Override
		protected void onLayout(boolean changed, int l, int t, int r, int b) {
			System.out.println("LT   " + name + ".onLayout(" + l + "," + t + " " + (r - l) + "x" + (b - t) + ")");
			super.onLayout(changed, l, t, r, b);
		}
	}

	private final Handler h = new Handler(Looper.getMainLooper());
	private FrameLayout player, controls, slot;
	private PlayerView exo;
	private LinearLayout bar, row;
	private ImageButton prev, rew, play, pause, ffwd, next;
	private int bw, bh;
	private String playing;

	private ImageButton button(int color) {
		ImageButton b = new ImageButton(this);
		GradientDrawable d = new GradientDrawable();
		d.setColor(color);
		d.setSize(bh * 3 / 4, bh * 3 / 4);
		b.setImageDrawable(d);
		b.setBackground(null);
		b.setFocusable(true);
		return b;
	}

	/* ReactExoplayerView.reLayout */
	private void reLayout(View v) {
		v.measure(View.MeasureSpec.makeMeasureSpec(player.getMeasuredWidth(), View.MeasureSpec.EXACTLY),
		          View.MeasureSpec.makeMeasureSpec(player.getMeasuredHeight(), View.MeasureSpec.EXACTLY));
		v.layout(v.getLeft(), v.getTop(), v.getMeasuredWidth(), v.getMeasuredHeight());
	}

	private static String box(View v) {
		return v.getLeft() + "," + v.getTop() + " " + v.getWidth() + "x" + v.getHeight() + (v.isLayoutRequested() ? " (layout requested)" : "");
	}

	private void log(String step) {
		System.out.println("LT " + step + ": slot " + box(slot) + ", pause " + box(pause) + ", ffwd " + box(ffwd) + ", next " + box(next)
		                   + "; row " + box(row) + ", bar " + box(bar) + ", controls " + box(controls)
		                   + (controls.getVisibility() == View.GONE ? " GONE" : ""));
	}

	@Override
	protected void onCreate(Bundle savedInstanceState) {
		super.onCreate(savedInstanceState);
		float dp = getResources().getDisplayMetrics().density;
		bw = Math.round(71 * dp);
		bh = Math.round(52 * dp);

		RnGroup rn = new RnGroup(this);
		rn.setBackgroundColor(Color.BLACK);
		setContentView(rn);
		player = new FrameLayout(this); /* ReactExoplayerView */
		rn.addView(player);
		exo = new PlayerView(this);
		player.addView(exo, new FrameLayout.LayoutParams(-1, -1));

		controls = new LogFrame(this, "controls"); /* LegacyPlayerControlView */
		bar = new LogRow(this, "bar");
		bar.setOrientation(LinearLayout.VERTICAL);
		LinearLayout live = new LinearLayout(this);
		live.setVisibility(View.GONE);
		bar.addView(live, new LinearLayout.LayoutParams(-2, -2));
		bar.addView(new View(this), new LinearLayout.LayoutParams(0, 0, 1f));
		row = new LogRow(this, "row");
		row.setOrientation(LinearLayout.HORIZONTAL);
		row.setGravity(Gravity.CENTER);
		row.setPadding(0, Math.round(4 * dp), 0, 0);
		bar.addView(row, new LinearLayout.LayoutParams(-1, -2));
		prev = button(Color.RED);
		rew = button(Color.YELLOW);
		play = button(Color.GREEN);
		pause = button(Color.BLUE);
		ffwd = button(Color.CYAN);
		next = button(Color.MAGENTA);
		row.addView(prev, new LinearLayout.LayoutParams(bw, bh));
		row.addView(rew, new LinearLayout.LayoutParams(bw, bh));
		slot = new LogFrame(this, "slot");
		LinearLayout.LayoutParams sp = new LinearLayout.LayoutParams(-2, -2);
		sp.gravity = Gravity.CENTER;
		row.addView(slot, sp);
		slot.addView(play, new FrameLayout.LayoutParams(bw, bh));
		slot.addView(pause, new FrameLayout.LayoutParams(bw, bh));
		pause.setVisibility(View.GONE); /* not playing yet */
		row.addView(ffwd, new LinearLayout.LayoutParams(bw, bh));
		row.addView(next, new LinearLayout.LayoutParams(bw, bh));
		LinearLayout bottom = new LinearLayout(this);
		bottom.setOrientation(LinearLayout.HORIZONTAL);
		bottom.setGravity(Gravity.CENTER_VERTICAL);
		TextView pos = new TextView(this);
		pos.setText("00:50");
		pos.setTextColor(Color.WHITE);
		bottom.addView(pos, new LinearLayout.LayoutParams(Math.round(65 * dp), -2));
		View timeBar = new View(this);
		timeBar.setBackgroundColor(Color.GRAY);
		bottom.addView(timeBar, new LinearLayout.LayoutParams(0, Math.round(8 * dp), 1f));
		TextView dur = new TextView(this);
		dur.setText("3:52:24");
		dur.setTextColor(Color.WHITE);
		bottom.addView(dur, new LinearLayout.LayoutParams(Math.round(65 * dp), -2));
		bar.addView(bottom, new LinearLayout.LayoutParams(-1, Math.round(50 * dp)));
		controls.addView(bar, new FrameLayout.LayoutParams(-1, -1));
		player.addView(controls, 1, new FrameLayout.LayoutParams(-1, -1)); /* addPlayerControl */

		h.post(new Runnable() {
			public void run() {
				/* the UI manager places the player; addPlayerControl's reLayout */
				player.measure(View.MeasureSpec.makeMeasureSpec(1920, View.MeasureSpec.EXACTLY),
				               View.MeasureSpec.makeMeasureSpec(1080, View.MeasureSpec.EXACTLY));
				player.layout(0, 0, 1920, 1080);
				reLayout(controls);
				log("placed");
			}
		});
		h.postDelayed(new Runnable() {
			public void run() {
				/* onPlaybackStateChanged, once: a GONE play or pause button becomes INVISIBLE, the slot gets the
				 * player's size */
				if (play.getVisibility() == View.GONE)
					play.setVisibility(View.INVISIBLE);
				if (pause.getVisibility() == View.GONE)
					pause.setVisibility(View.INVISIBLE);
				reLayout(slot);
				log("first state change");
			}
		}, 1000);
		h.postDelayed(new Runnable() {
			public void run() {
				/* playing: updatePlayPauseButton; refreshControlsStyles hides previous and next */
				play.setVisibility(View.GONE);
				pause.setVisibility(View.VISIBLE);
				prev.setImageAlpha(0);
				next.setImageAlpha(0);
				rew.setImageAlpha(255);
				ffwd.setImageAlpha(255);
				log("playing");
			}
		}, 1500);
		h.postDelayed(new Runnable() {
			public void run() {
				log("while playing");
				if (ffwd.getLeft() != slot.getLeft() + bw || next.getLeft() + bw > row.getWidth() || pause.getLeft() != 0)
					playing = "while playing fast-forward at " + ffwd.getLeft() + " of " + row.getWidth() + ", ";
			}
		}, 2500);
		h.postDelayed(new Runnable() {
			public void run() {
				controls.setVisibility(View.GONE); /* the controls time out */
				log("hidden");
			}
		}, 3000);
		h.postDelayed(new Runnable() {
			public void run() {
				/* OK: togglePlayerControlVisibility */
				reLayout(exo);
				reLayout(controls);
				controls.setVisibility(View.VISIBLE);
				log("OK");
			}
		}, 5000);
		h.postDelayed(new Runnable() {
			public void run() {
				log("after OK");
				boolean ok = slot.getWidth() == bw && slot.getHeight() == bh && pause.getWidth() == bw
				             && ffwd.getLeft() + bw <= row.getWidth() && next.getLeft() + bw <= row.getWidth()
				             && slot.getLeft() == rew.getLeft() + bw && ffwd.getLeft() == slot.getLeft() + bw;
				System.out.println(ok && playing == null ? "laytest: PASS (the slot is a button again: pause, fast-forward and next in the row)"
				                   : "laytest: FAIL (" + (playing != null ? playing : "") + "after OK slot " + slot.getWidth() + "x"
				                     + slot.getHeight() + ", button " + bw + "x" + bh + ", fast-forward at " + ffwd.getLeft() + " of "
				                     + row.getWidth() + ")");
			}
		}, 7000);
	}
}
