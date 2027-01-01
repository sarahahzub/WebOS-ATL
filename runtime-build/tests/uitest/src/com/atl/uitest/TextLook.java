package com.atl.uitest;

import android.graphics.Color;
import android.graphics.Paint;
import android.text.SpannableString;
import android.text.StaticLayout;
import android.text.Layout;
import android.text.TextPaint;
import android.text.TextUtils;
import android.text.style.CharacterStyle;
import android.view.View;
import android.widget.Button;
import android.widget.TextView;

/* Texts that are cut after some lines, with letter spacing and with lines under and through them. */
final class TextLook {
	static final String LONG = "The quick brown fox jumps over the lazy dog and runs on through the wood until it is dark";
	final MainActivity a;
	int n;

	TextLook(MainActivity a) { this.a = a; }

	void check(String name, boolean ok) {
		int x = 20 + n % 10 * 60, y = 60 + n++ / 10 * 60;
		View v = new View(a);
		v.setBackgroundColor(ok ? Color.GREEN : Color.RED);
		a.root.addView(v, a.at(x, y, 40, 40));
		a.tile(name, x, y, 40, 40, Color.GREEN);
	}

	int height(TextView t, int width) {
		t.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.AT_MOST), 0);
		return t.getMeasuredHeight();
	}

	TextView text(String s) {
		TextView t = new TextView(a);
		t.setTextSize(20);
		t.setText(s);
		return t;
	}

	int width(TextView t) {
		t.measure(0, 0);
		return t.getMeasuredWidth();
	}

	/* a text fits into the width that was measured for it, however that was asked */
	void fits() {
		int[] bad = new int[5];
		TextPaint p = new TextPaint();
		for (String s : new String[] {"Aceptar", "NEW VERSION", "OK", "i", "Sign in with a code", "\u00c4rger 42"})
			for (float spacing : new float[] {0, .02f, .0892857f, .3f, 1})
				for (int size : new int[] {13, 28, 41}) {
					p.setTextSize(size);
					p.setLetterSpacing(spacing);
					float w = p.measureText(s), sum = 0;
					float[] each = new float[s.length()];
					p.getTextWidths(s, each);
					for (float one : each)
						sum += one;
					if (lines(s, p, w) != 1) bad[0]++;
					if (lines(s, p, Layout.getDesiredWidth(s, p)) != 1) bad[1]++;
					if (lines(s, p, new StaticLayout(s, p, 5000, Layout.Alignment.ALIGN_NORMAL, 1, 0, false).getLineWidth(0)) != 1) bad[2]++;
					if (Math.abs(sum - w) > .1f || p.breakText(s, true, w + .1f, null) != s.length()) bad[3]++;
					TextView t = text(s);
					t.setTextSize(0, size);
					t.setLetterSpacing(spacing);
					if (Math.abs(width(t) - w) > 2) bad[4]++;
				}
		android.util.Log.i(MainActivity.T, "texts that do not fit, of 90: " + java.util.Arrays.toString(bad));
		String[] names = {"fits-measured", "fits-desired", "fits-line-width", "widths-add-up", "view-as-paint"};
		for (int i = 0; i < bad.length; i++)
			check(names[i], bad[i] == 0);
	}

	static int lines(String s, TextPaint p, float width) {
		return new StaticLayout(s, p, (int)Math.ceil(width), Layout.Alignment.ALIGN_NORMAL, 1, 0, false).getLineCount();
	}

	/* the last letter is there, not an ellipsis */
	void lastLetter(String name, TextView b, int y) {
		b.setBackground(null);
		b.setPadding(20, 0, 20, 0);
		b.setMinWidth(0);
		b.setMinimumWidth(0);
		b.setSingleLine(true);
		b.setEllipsize(TextUtils.TruncateAt.END);
		b.setAllCaps(false);
		b.setTextColor(Color.BLUE);
		b.setTextSize(0, 60);
		b.setLetterSpacing(.2f);
		b.setText("\u2588\u2588\u2588\u2588");
		TextPaint p = new TextPaint();
		p.setTextSize(60);
		int w = width(b), block = (int)p.measureText("\u2588");
		a.root.addView(b, a.at(20, y, -2, 120));
		a.tile(name, 20 + w - 20 - 12 - block / 2, y + (b instanceof Button ? 60 : 36), 0, 0, Color.BLUE);
	}

	void start() {
		lastLetter("button-last-letter", new Button(a), 560);
		lastLetter("view-last-letter", new TextView(a), 700);
		TextView t = text(LONG);
		int all = height(t, 400), one = height(text("The"), 400);
		check("wraps", all >= 3 * one);
		t.setMaxLines(2);
		check("two-lines", height(t, 400) > one && height(t, 400) < 2.5f * one);
		t.setEllipsize(TextUtils.TruncateAt.END);
		check("two-lines-ellipsis", height(t, 400) > one && height(t, 400) < 2.5f * one && t.getEllipsize() == TextUtils.TruncateAt.END);
		t.setSingleLine(true);
		check("one-line", height(t, 400) < 1.5f * one && t.getMeasuredWidth() <= 400);
		t.setSingleLine(false);
		check("all-lines-again", height(t, 400) == all);
		t = text("The");
		t.setLines(3);
		check("three-lines-high", height(t, 400) > 2.5f * one);

		t = text("spacing");
		int w = width(t);
		t.setLetterSpacing(.5f);
		int gain = width(t) - w, expect = Math.round(7 * .5f * t.getTextSize());
		check("letter-spacing-view", Math.abs(gain - expect) <= 1 && t.getLetterSpacing() == .5f);

		Paint p = new Paint();
		check("defaults", p.getTextScaleX() == 1 && p.getLetterSpacing() == 0 && !p.isUnderlineText());
		TextPaint used = new TextPaint();
		used.setColor(Color.RED);
		used.setLetterSpacing(1);
		used.reset();
		check("text-paint-reset", used.getLetterSpacing() == 0 && used.getColor() == Color.BLACK && text("").getLetterSpacing() == 0);
		p.setTextSize(40);
		float plain = p.measureText("spacing");
		p.setLetterSpacing(.5f);
		check("letter-spacing-paint", Math.abs(p.measureText("spacing") - plain - 140) < 1);
		fits();
		p.setLetterSpacing(0);
		check("letter-spacing-off", p.measureText("spacing") == plain);
		p.setFlags(Paint.UNDERLINE_TEXT_FLAG | Paint.STRIKE_THRU_TEXT_FLAG);
		check("flags", p.isUnderlineText() && p.isStrikeThruText() && new Paint(p).isUnderlineText());

		t = text("price");
		t.setTextSize(60);
		t.setTextColor(Color.GREEN);
		t.setPaintFlags(t.getPaintFlags() | Paint.STRIKE_THRU_TEXT_FLAG);
		a.root.addView(t, a.at(20, 200, 300, 160));
		check("paint-flags", (t.getPaintFlags() & Paint.STRIKE_THRU_TEXT_FLAG) != 0);
		a.root.addView(new Lines(a), a.at(400, 200, 700, 400));
		t = text(LONG);
		t.setMaxLines(2);
		a.root.addView(t, a.at(20, 400, 340, -2));
	}

	/* the lines drawn by a canvas and by a layout whose span turns the line on, as Compose's do */
	static final class Lines extends View {
		int found;
		Lines(MainActivity a) { super(a); }

		static final class Under extends CharacterStyle {
			@Override public void updateDrawState(TextPaint p) { p.setUnderlineText(true); }
		}

		@Override protected void onDraw(android.graphics.Canvas c) {
			TextPaint p = new TextPaint();
			p.setTextSize(60);
			p.setColor(Color.BLUE);
			p.setUnderlineText(true);
			p.setStrikeThruText(true);
			c.drawText("canvas", 0, 60, p);
			p.setUnderlineText(false);
			p.setStrikeThruText(false);
			SpannableString s = new SpannableString("one span two");
			s.setSpan(new Under(), 4, 8, 0);
			c.translate(0, 100);
			new StaticLayout(s, p, 600, Layout.Alignment.ALIGN_NORMAL, 1, 0, false).draw(c);
			p.setLetterSpacing(.3f);
			c.translate(0, 100);
			c.drawText("spaced", 0, 60, p);
		}
	}
}
