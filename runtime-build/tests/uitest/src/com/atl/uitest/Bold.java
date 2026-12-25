package com.atl.uitest;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.text.Layout;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.text.style.MetricAffectingSpan;
import android.text.style.TypefaceSpan;
import android.util.Log;
import android.util.TypedValue;
import android.view.View;
import android.widget.TextView;

/** The weight of a Typeface: the stem of a bold letter covers a place that stays empty next to a normal one. */
final class Bold {
	private static final int OK = 0xff22cc66, WRONG = 0xffcc2222, BACK = 0xff101010, SIZE = 200;
	private final MainActivity a;

	Bold(MainActivity a) { this.a = a; }

	private static TextPaint paint() {
		TextPaint p = new TextPaint(Paint.ANTI_ALIAS_FLAG);
		p.setTextSize(SIZE);
		p.setColor(OK);
		return p;
	}

	private static TextPaint paint(Typeface face) {
		TextPaint p = paint();
		p.setTypeface(face);
		return p;
	}

	/** an app's own span, as Compose and font libraries have it */
	static final class OwnSpan extends MetricAffectingSpan {
		@Override public void updateDrawState(TextPaint p) { p.setTypeface(Typeface.create(Typeface.DEFAULT, 700, false)); p.setColor(OK); }
		@Override public void updateMeasureState(TextPaint p) { p.setTypeface(Typeface.create(Typeface.DEFAULT, 700, false)); }
	}

	/** a heading or a small cent sign: the size changes in both methods, and a text gets only one of them */
	static final class TwiceAsBig extends MetricAffectingSpan {
		@Override public void updateDrawState(TextPaint p) { p.setTextSize(p.getTextSize() * 2); }
		@Override public void updateMeasureState(TextPaint p) { p.setTextSize(p.getTextSize() * 2); }
	}

	static final class Letter extends View {
		private final TextPaint paint;
		private final Layout layout;

		Letter(Context context, TextPaint paint, Object span) {
			super(context);
			this.paint = paint;
			setBackgroundColor(BACK);
			if (span == null) {
				layout = null;
				return;
			}
			SpannableString s = new SpannableString("I");
			s.setSpan(span, 0, 1, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
			layout = new StaticLayout(s, paint, 200, Layout.Alignment.ALIGN_NORMAL, 1, 0, false);
		}

		@Override protected void onDraw(Canvas canvas) {
			if (layout != null)
				layout.draw(canvas);
			else
				canvas.drawText("I", 0, 190, paint);
		}
	}

	/** where the stem ends: it depends on the font */
	private static int right(Typeface face) {
		Bitmap b = Bitmap.createBitmap(200, 260, Bitmap.Config.ARGB_8888);
		new Canvas(b).drawText("I", 0, 190, paint(face));
		int x = b.getWidth() - 1;
		while (x > 0 && Color.alpha(b.getPixel(x, 130)) < 128)
			x--;
		return x;
	}

	private final int normal = right(Typeface.DEFAULT), bold = right(Typeface.DEFAULT_BOLD);
	private int n;

	private void add(String name, View v, boolean bold) {
		int x = n % 5 * 220, y = 40 + n / 5 * 280;
		n++;
		a.root.addView(v, a.at(x, y, 200, 260));
		a.tile(name, x + (normal + this.bold + 1) / 2, y + 130, 0, 0, bold ? OK : BACK);
	}

	private static float width(Typeface face, String text) { return paint(face).measureText(text); }

	void start() {
		add("normal", new Letter(a, paint(), null), false);
		add("medium-stays-normal", new Letter(a, paint(Typeface.create("sans-serif-medium", 0)), null), false);
		add("default-bold", new Letter(a, paint(Typeface.DEFAULT_BOLD), null), true);
		add("weight-700", new Letter(a, paint(Typeface.create(Typeface.DEFAULT, 700, false)), null), true);
		add("style-bold", new Letter(a, paint(Typeface.create(Typeface.DEFAULT, Typeface.BOLD)), null), true);
		TextPaint fake = paint();
		fake.setFakeBoldText(true);
		add("fake-bold", new Letter(a, fake, null), true);
		add("typeface-span", new Letter(a, paint(), new TypefaceSpan(Typeface.DEFAULT_BOLD)), true);
		TextPaint white = paint();
		white.setColor(Color.WHITE);
		add("own-span", new Letter(a, white, new OwnSpan()), true);
		TextView t = new TextView(a);
		t.setBackgroundColor(BACK);
		t.setTextColor(OK);
		t.setTextSize(TypedValue.COMPLEX_UNIT_PX, SIZE);
		t.setText("I");
		t.setTypeface(Typeface.DEFAULT_BOLD);
		add("text-view", t, true);

		SpannableString big = new SpannableString("MMMM");
		big.setSpan(new TwiceAsBig(), 0, 4, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
		float one = width(Typeface.DEFAULT, "MMMM"), two = Layout.getDesiredWidth(big, paint());

		Paint p = paint();
		float up = p.ascent(), down = p.descent();
		boolean ok = bold > normal + 2 && two > one * 1.9f && two < one * 2.1f && width(Typeface.DEFAULT_BOLD, "Wide") > width(Typeface.DEFAULT, "Wide") + 1
		             && Math.abs(width(Typeface.MONOSPACE, "i") - width(Typeface.MONOSPACE, "M")) < 1
		             && width(Typeface.DEFAULT, "M") > width(Typeface.DEFAULT, "i") + 20
		             && Typeface.DEFAULT_BOLD.getStyle() == Typeface.BOLD && Typeface.create((Typeface)null, Typeface.ITALIC).isItalic()
		             && new TextPaint(paint(Typeface.DEFAULT_BOLD)).getTypeface().isBold()
		             && up < -SIZE * .7f && up > -SIZE * 1.2f && down > SIZE * .1f && down < SIZE * .4f;
		Log.i(MainActivity.T, "I ends at " + normal + ", bold at " + bold + ", bold " + width(Typeface.DEFAULT_BOLD, "Wide") + ", normal " + width(Typeface.DEFAULT, "Wide") + ", twice as big " + two / one + ", ascent " + up + ", descent " + down);
		View v = new View(a);
		v.setBackgroundColor(ok ? OK : WRONG);
		a.root.addView(v, a.at(0, 620, 300, 100));
		a.tile("typeface-measuring", 0, 620, 300, 100, OK);
	}
}
