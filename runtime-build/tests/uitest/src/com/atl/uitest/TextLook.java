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

	void start() {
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
		check("letter-spacing-view", Math.abs(gain - expect) <= expect / 6 && t.getLetterSpacing() == .5f);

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
		check("letter-spacing-paint", Math.abs(p.measureText("spacing") - plain - 140) <= 24);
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
