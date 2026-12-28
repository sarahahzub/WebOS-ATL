package com.atl.uitest;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ColorFilter;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.util.Base64;
import android.util.Log;
import android.view.View;
import android.widget.ImageView;
import android.widget.TextView;
import java.io.File;
import java.io.FileOutputStream;

/* A font of the app itself, as icon fonts are: its only letter, U+E000, is a square from 0.1 to 0.9 of the text size,
 * standing on the baseline. No other font has it. */
final class AppFont {
	static final String FONT =
		"AAEAAAAKAIAAAwAgT1MvMiWnNxQAAAEoAAAAYGNtYXAADOBTAAABkAAAADRnbHlmJDW7+wAAAcwAAAAaaGVhZDGssDIAAACsAAAANmhoZWEH0g" +
		"OGAAAA5AAAACRobXR4BEwAAAAAAYgAAAAGbG9jYQANAAAAAAHEAAAABm1heHAABAAGAAABCAAAACBuYW1laxS+aQAAAegAAABvcG9zdAADAAAA" +
		"AAJYAAAAIAABAAAAAQAAv94Rrl8PPPUAAwPoAAAAAOdXNhkAAAAA51c2GQBkAAADhAMgAAAAAwACAAAAAAAAAAEAAAPo/zgAAAPoAGQAZAOEAA" +
		"EAAAAAAAAAAAAAAAAAAAABAAEAAAACAAQAAQAAAAAAAgAAAAAAAAAAAAAAAAAAAAAAAwPoAZAABQAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA" +
		"AAAAAAAAAAAAAAAAEAAAAAAAAAAAAAAAPz8/PwAA4ADgAAPoAAAAAAPoAMgAAAAAAAAAAAAAAAAAAAAgAAAD6AAAAGQAAAAAAAIAAAADAAAAFA" +
		"ADAAEAAAAUAAQAIAAAAAQABAABAADgAP//AADgAP//IAEAAQAAAAAAAAAAAA0AAAABAGQAAAOEAyAAAwAAMxEhEWQDIAMg/OAAAAAAAAAEADYA" +
		"AQAAAAAAAQAMAAAAAQAAAAAAAgAHAAwAAwABBAkAAQAYABMAAwABBAkAAgAOACtVaXRlc3QgQmxvY2tSZWd1bGFyAFUAaQB0AGUAcwB0ACAAQg" +
		"BsAG8AYwBrAFIAZQBnAHUAbABhAHIAAAMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=";
	static final String LETTER = "\ue000";

	/* a variable font: its only letter, U+E001, is a block from 0.1 to 0.5 of the text size at weight 400, to 0.9 at 900 */
	static final String VARIABLE =
		"AAEAAAAMAIAAAwBAT1MvMiWoNxUAAAFIAAAAYGNtYXAADOBUAAABsAAAADRmdmFyfh1pkgAAAswAAAAkZ2x5ZpQ1umkAAAHsAAAAGmd2YXKXm5HB" +
		"AAAC8AAAAC5oZWFkMB0ZTgAAAMwAAAA2aGhlYQZCBRYAAAEEAAAAJGhtdHgETAAAAAABqAAAAAZsb2NhAA0AAAAAAeQAAAAGbWF4cAAEAAYAAAEo" +
		"AAAAIG5hbWWhfc7MAAACCAAAAKJwb3N0AAMAAAAAAqwAAAAgAAEAAAABAAB/6F1RXw889QADA+gAAAAA51dqpwAAAADnV2qnAGQAAAH0AyAAAAAD" +
		"AAIAAAAAAAAAAQAAA+j/OAAAA+gAZAH0AfQAAQAAAAAAAAAAAAAAAAAAAAEAAQAAAAIABAABAAAAAAACAAAAAAAAAAAAAAAAAAAAAAADA+gBkAAF" +
		"AAQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQAAAAAAAAAAAAAAA/Pz8/AADgAeABA+gAAAAAA+gAyAAAAAAAAAAAAAAAAAAA" +
		"ACAAAAPoAAAAZAAAAAAAAgAAAAMAAAAUAAMAAQAAABQABAAgAAAABAAEAAEAAOAB//8AAOAB//8gAAABAAAAAAAAAAAADQAAAAEAZAAAAfQDIAAD" +
		"AAAzESERZAGQAyD84AAAAAAAAAYATgABAAAAAAABAA8AAAABAAAAAAACAAcADwABAAAAAAEAAAYAFgADAAEECQABAB4AHAADAAEECQACAA4AOgAD" +
		"AAEECQEAAAwASFVpdGVzdCBWYXJpYWJsZVJlZ3VsYXJXZWlnaHQAVQBpAHQAZQBzAHQAIABWAGEAcgBpAGEAYgBsAGUAUgBlAGcAdQBsAGEAcgBX" +
		"AGUAaQBnAGgAdAAAAAMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQAAABAAAgABABQAAAAId2dodAGQAAABkAAAA4QAAAAAAQAAAQAA" +
		"AAEAAAAAABoAAgAAAAAAGgAAAAAACoABAAoACIAAQAAAgUEBkAGQg4cAAAA=";
	static final String VARIABLE_LETTER = "\ue001";

	/* text on a canvas, 200 px high */
	static final class Letter extends View {
		final Paint p = new Paint();
		String text = LETTER;
		Letter(Context c, Typeface f) { super(c); p.setTypeface(f); p.setTextSize(200); p.setColor(Color.GREEN); }
		@Override protected void onDraw(Canvas c) { c.drawColor(Color.RED); c.drawText(text, 0, 180, p); }
	}

	/* an icon that draws its letter in its own size, whatever its bounds are */
	static final class Icon extends Drawable {
		final Paint p = new Paint();
		Icon(Typeface f) { p.setTypeface(f); p.setTextSize(400); p.setColor(Color.GREEN); }
		@Override public int getIntrinsicWidth() { return 400; }
		@Override public int getIntrinsicHeight() { return 400; }
		@Override public void draw(Canvas c) { c.drawText(LETTER, 0, 360, p); }
		@Override public void setAlpha(int a) {}
		@Override public void setColorFilter(ColorFilter f) {}
		@Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
	}

	static void weight(MainActivity a, String name, int x, String settings, int expect) {
		File file = new File(a.getCacheDir(), "variable.ttf");
		try (FileOutputStream out = new FileOutputStream(file)) {
			out.write(Base64.decode(VARIABLE, Base64.DEFAULT));
		} catch (java.io.IOException e) {
			Log.e(MainActivity.T, "font", e);
		}
		Letter l = new Letter(a, new Typeface.Builder(file).setFontVariationSettings(settings).build());
		l.text = VARIABLE_LETTER;
		a.root.addView(l, a.at(x, 400, 200, 200));
		a.tile(name + "-left", x + 60, 500, 0, 0, Color.GREEN);
		a.tile(name + "-right", x + 150, 500, 0, 0, expect);
	}

	static void start(MainActivity a) {
		weight(a, "variable-400", 0, "'wght' 400", Color.RED);
		weight(a, "variable-900", 240, "'wght' 900", Color.GREEN);
		Typeface f = null;
		try {
			File file = new File(a.getCacheDir(), "block.ttf");
			try (FileOutputStream out = new FileOutputStream(file)) {
				out.write(Base64.decode(FONT, Base64.DEFAULT));
			}
			f = Typeface.createFromFile(file);
		} catch (java.io.IOException e) {
			Log.e(MainActivity.T, "font", e);
		}
		a.root.addView(new Letter(a, f), a.at(0, 40, 200, 200));
		/* the font has no bold and no slanted face: a thicker letter goes over its right edge at 180, a slanted one leaves its upper left */
		a.root.addView(new Letter(a, Typeface.create(f, Typeface.BOLD)), a.at(480, 400, 200, 200));
		a.tile("letter-made-bold", 480 + 181, 500, 0, 0, Color.GREEN);
		a.root.addView(new Letter(a, Typeface.create(f, Typeface.ITALIC)), a.at(720, 400, 200, 200));
		a.tile("letter-made-slanted", 720 + 30, 400 + 30, 0, 0, Color.RED);
		a.tile("letter-made-slanted-foot", 720 + 30, 400 + 170, 0, 0, Color.GREEN);
		a.tile("letter-on-canvas", 0, 40, 200, 200, Color.GREEN);

		TextView t = new TextView(a);
		t.setTypeface(f);
		t.setTextSize(android.util.TypedValue.COMPLEX_UNIT_PX, 200);
		t.setTextColor(Color.GREEN);
		t.setBackgroundColor(Color.RED);
		t.setText(LETTER);
		a.root.addView(t, a.at(240, 40, 200, 300));
		a.tile("letter-in-textview", 240, 40, 200, 240, Color.GREEN);

		ImageView i = new ImageView(a);
		i.setBackgroundColor(Color.RED);
		i.setImageDrawable(new Icon(f));
		a.root.addView(i, a.at(480, 40, 200, 200));
		a.tile("icon-is-scaled", 480 + 60, 40 + 60, 200, 200, Color.GREEN); /* near the letter's lower right corner */

		Paint p = new Paint();
		p.setTypeface(f);
		p.setTextSize(200);
		Rect r = new Rect();
		p.getTextBounds(LETTER, 0, 1, r);
		Log.i(MainActivity.T, "bounds " + r + " width " + p.measureText(LETTER));
		boolean ok = Math.abs(r.left - 20) <= 2 && Math.abs(r.right - 180) <= 2 && Math.abs(r.top + 160) <= 2 && Math.abs(r.bottom) <= 2;
		a.root.addView(ViewEvents.color(a, ok), a.at(720, 40, 200, 200));
		a.tile("bounds-are-the-drawn-shape", 720, 40, 200, 200, Color.GREEN);
	}
}
