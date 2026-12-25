package com.atl.uitest;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RenderNode;
import android.text.Layout;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.text.style.ForegroundColorSpan;
import android.util.Log;
import android.view.View;
import android.widget.ImageView;

/** Text drawn on a Canvas is as wide as it was measured, and keeps the colours of its spans. */
final class Text {
	private static final int OK = 0xff22cc66, WRONG = 0xffcc2222, BACK = 0xff101010, W = 900, H = 120, LEFT = 20;
	/* pairs that are set closer together, and a block as the last letter */
	private static final String BLOCK = "\u2588", TEXT = "Test Tea To AV Wave Te" + BLOCK;
	private final MainActivity a;

	Text(MainActivity a) { this.a = a; }

	private static TextPaint paint() {
		TextPaint p = new TextPaint(Paint.ANTI_ALIAS_FLAG);
		p.setTextSize(48);
		p.setColor(OK);
		return p;
	}

	/** hands the text on, as Compose's own Canvas does */
	static final class Wrapper extends Canvas {
		private final Canvas to;

		Wrapper(Canvas to) { this.to = to; }

		@Override public void drawText(String text, int start, int end, float x, float y, Paint paint) {
			to.drawText(text, start, end, x, y, paint);
		}

		@Override public void drawText(CharSequence text, int start, int end, float x, float y, Paint paint) {
			to.drawText(text, start, end, x, y, paint);
		}
	}

	static final class Drawn extends View {
		private final Layout layout;
		private final String text;
		private final RenderNode node = new RenderNode("text");

		Drawn(Context context, Layout layout, String text) {
			super(context);
			this.layout = layout;
			this.text = text;
			setBackgroundColor(BACK);
		}

		@Override protected void onDraw(Canvas canvas) {
			if (layout == null) {
				canvas.drawText(text, LEFT, 70, paint());
				return;
			}
			node.setPosition(LEFT, 20, W, H);
			layout.draw(new Wrapper(node.beginRecording(W - LEFT, H - 20)));
			node.endRecording();
			canvas.drawRenderNode(node);
		}
	}

	private void add(String name, View v, int y, float width, float block) {
		a.root.addView(v, a.at(0, y, W, H));
		a.tile(name + "-last-letter", Math.round(LEFT + width - block / 2) - 2, y + 50, 4, 10, OK);
		a.tile(name + "-ends-there", Math.round(LEFT + width) + 2, y + 50, 4, 10, BACK);
	}

	/** wraps a long text by itself, as readers do: every line full, none too wide, in linear time */
	private static boolean wraps(TextPaint p) {
		StringBuilder b = new StringBuilder();
		while (b.length() < 6000)
			b.append("Te\u0301st a\ud83d\ude00 wave ").append(b.length());
		String s = b.toString();
		long t = System.nanoTime();
		boolean ok = true;
		int lines = 0;
		for (int i = 0; i < s.length(); lines++) {
			int n = p.breakText(s, i, s.length(), true, W, null);
			if (n <= 0)
				return false;
			float width = p.measureText(s, i, i + n);
			ok &= width < W + 2 && (width > W - 80 || i + n == s.length()) && !Character.isLowSurrogate(s.charAt(i));
			i += n;
		}
		long ms = (System.nanoTime() - t) / 1000000;
		Log.i(MainActivity.T, "wrapped " + s.length() + " chars into " + lines + " lines " + ok + " in " + ms + " ms");
		return ok && ms < 4000;
	}

	void start() {
		TextPaint p = paint();
		float width = p.measureText(TEXT), block = p.measureText(BLOCK);
		add("text", new Drawn(a, null, TEXT), 40, width, block);

		SpannableString s = new SpannableString(TEXT);
		s.setSpan(new ForegroundColorSpan(OK), TEXT.length() - 1, TEXT.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
		TextPaint white = new TextPaint(p);
		white.setColor(0xffffffff);
		float desired = Layout.getDesiredWidth(s, white);
		add("layout-with-span", new Drawn(a, new StaticLayout(s, white, W, Layout.Alignment.ALIGN_NORMAL, 1, 0, false), null), 200, desired, block);
		/* the text's own colour is see-through, that of the span is not */
		TextPaint faint = new TextPaint(white);
		faint.setAlpha(0x60);
		add("solid-span", new Drawn(a, new StaticLayout(s, faint, W, Layout.Alignment.ALIGN_NORMAL, 1, 0, false), null), 480, desired, block);
		/* Canvas.drawText() draws one line, whatever is in the text */
		String breaks = "\nTest Tea\r\nTo AV\u2028Wave Te" + BLOCK;
		add("line-breaks", new Drawn(a, null, breaks), 620, p.measureText(breaks), block);
		Bitmap b = Bitmap.createBitmap(W, H, Bitmap.Config.ARGB_8888);
		Canvas c = new Canvas(b);
		c.drawColor(BACK);
		c.drawText(breaks, LEFT, 70, p);
		ImageView picture = new ImageView(a);
		picture.setImageBitmap(b);
		add("line-breaks-in-a-bitmap", picture, 760, p.measureText(breaks), block);

		float[] w = new float[TEXT.length()], broken = new float[1];
		int n = p.getTextWidths(TEXT, w);
		float sum = 0;
		for (float f : w)
			sum += f;
		int fits = p.breakText(TEXT, true, sum - 1, broken);
		boolean ok = n == TEXT.length() && Math.abs(sum - width) < 2 && fits == TEXT.length() - 1 && Math.abs(broken[0] - (sum - w[n - 1])) < 1
		             && white.getTextSize() == 48 && Math.abs(desired - width) < 2
		             && Math.abs(p.measureText("Hill\nHill") - p.measureText("HillHill")) < 2 && wraps(p);
		Log.i(MainActivity.T, "measured " + width + ", widths " + sum + ", desired " + desired + ", fits " + fits + " of " + n + " (" + broken[0] + "), copied size " + white.getTextSize());
		View v = new View(a);
		v.setBackgroundColor(ok ? OK : WRONG);
		a.root.addView(v, a.at(0, 360, 300, 100));
		a.tile("text-measuring", 0, 360, 300, 100, OK);
	}
}
