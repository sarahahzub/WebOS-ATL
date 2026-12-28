package com.atl.uitest;

import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.view.View;
import android.view.ViewGroup;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.RadioButton;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;

/* What a text, a check box and a scroll view answer, and what they do with what they are told. */
final class TextState {
	final MainActivity a;
	final Calls calls;

	TextState(MainActivity a) {
		this.a = a;
		calls = new Calls(a);
	}

	static void equal(String what, Object got, Object want) {
		if (!want.equals(got))
			throw new AssertionError(what + " is " + got + ", not " + want);
	}

	TextView text(int y, int w, String s) {
		TextView t = new TextView(a);
		t.setText(s);
		a.root.addView(t, a.at(20, y, w, ViewGroup.LayoutParams.WRAP_CONTENT));
		return t;
	}

	void start() {
		final TextView plain = text(200, 600, "one\ntwo\nthree"), spaced = text(300, 600, "one\ntwo\nthree"), single = text(450, 600, "one"), wide = text(500, 600, "one"), cut = text(550, 600, "a\nb\nc\nd");
		spaced.setLineSpacing(10, 1);
		wide.setLineSpacing(10, 1);
		cut.setMaxLines(2);
		final EditText edit = new EditText(a);
		edit.setHint("\u2588\u2588\u2588\u2588");
		edit.setHintTextColor(Color.RED);
		edit.setTextSize(30);
		a.root.addView(edit, a.at(700, 200, 300, 60));
		final CheckBox box = new CheckBox(a);
		box.setText("\u2588\u2588\u2588\u2588\u2588\u2588");
		box.setTextColor(Color.BLUE);
		box.setTextSize(30);
		a.root.addView(box, a.at(700, 300, 400, 60));
		final ScrollView scroll = new ScrollView(a);
		scroll.setFillViewport(true);
		final View small = new View(a);
		small.setBackgroundColor(Color.GREEN);
		scroll.addView(small, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
		a.root.addView(scroll, a.at(1200, 200, 200, 300));
		a.root.postDelayed(new Runnable() {
			@Override public void run() {
				calls.check("colours", new Calls.Check() {
					@Override public void run() {
						TextView t = new TextView(a);
						t.setTextColor(new ColorStateList(new int[][] {{android.R.attr.state_selected}, {}}, new int[] {Color.RED, Color.GREEN}));
						equal("colour", t.getCurrentTextColor(), Color.GREEN);
						t.setSelected(true);
						equal("selected colour", t.getCurrentTextColor(), Color.RED);
						t.setTextColor(Color.BLUE);
						t.setSelected(false);
						equal("plain colour", t.getCurrentTextColor(), Color.BLUE);
						if (new TextView(a).getHint() != null)
							throw new AssertionError("hint " + new TextView(a).getHint());
					}
				});
				calls.check("appearance", new Calls.Check() {
					@Override public void run() {
						TextView t = new TextView(a);
						t.setTextAppearance(android.R.style.TextAppearance_Material_Display1);
						if (t.getTextSize() < 30)
							throw new AssertionError("size " + t.getTextSize());
					}
				});
				calls.check("lines", new Calls.Check() {
					@Override public void run() {
						equal("lines", plain.getLineCount(), 3);
						equal("lines behind the limit", cut.getLineCount(), 4);
						if (Math.abs(spaced.getHeight() - plain.getHeight() - 20) > 1) /* heights of lines are rounded */
							throw new AssertionError("extra height of three lines is " + (spaced.getHeight() - plain.getHeight()));
						if (cut.getHeight() > single.getHeight() * 2 + 1)
							throw new AssertionError("height of two lines is " + cut.getHeight());
						equal("the text", cut.getText().toString(), "a\nb\nc\nd");
						equal("extra height of one line", wide.getHeight() - single.getHeight(), 0);
					}
				});
				calls.check("compound", new Calls.Check() {
					@Override public void run() {
						for (TextView t : new TextView[] {new CheckBox(a), new RadioButton(a), new Switch(a)}) {
							equal("no text", t.getText().toString(), "");
							t.setText("abc", TextView.BufferType.NORMAL);
							equal("text", t.getText().toString(), "abc");
						}
						TextView t = new TextView(a);
						Drawable d = new ColorDrawable(Color.RED);
						d.setBounds(0, 0, 24, 24);
						t.setPadding(5, 0, 0, 0);
						t.setCompoundDrawablePadding(8);
						t.setCompoundDrawables(d, null, null, null);
						equal("padding", t.getCompoundPaddingLeft(), 37);
					}
				});
				calls.check("fill", new Calls.Check() {
					@Override public void run() { equal("child's height", small.getHeight(), 300); }
				});
				a.tile("filled", 1200, 480, 200, 10, Color.GREEN);
				a.tile("hint-colour", 720, 225, 0, 0, Color.RED);
				a.tile("check-box-colour", 780, 330, 0, 0, Color.BLUE);
			}
		}, 1000);
		a.root.postDelayed(new MainActivity.Step(a, 99), 2500);
	}
}
