package com.atl.skiatest;

import android.content.Context;
import android.graphics.*;
import android.view.View;

/* each cell of a 4 x 3 grid draws one thing Android's Canvas can do; labels are drawn last */
public class TestView extends View {
	private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
	private Bitmap checker;

	public TestView(Context c) {
		super(c);
		checker = Bitmap.createBitmap(8, 8, Bitmap.Config.ARGB_8888);
		for (int y = 0; y < 8; y++)
			for (int x = 0; x < 8; x++)
				checker.setPixel(x, y, ((x + y) & 1) == 0 ? Color.rgb(200, 30, 30) : Color.rgb(30, 30, 200));
	}

	private void cell(Canvas c, int col, int row, String label, Runnable draw) {
		int w = getWidth() / 4, h = getHeight() / 3;
		c.save();
		c.translate(col * w, row * h);
		c.clipRect(4, 4, w - 4, h - 4);
		p.reset();
		p.setAntiAlias(true);
		p.setColor(Color.WHITE);
		c.drawRect(0, 0, w, h, p);
		c.save();
		c.translate(8, 24);
		draw.run();
		c.restore();
		p.reset();
		p.setAntiAlias(true);
		p.setColor(Color.BLACK);
		p.setTextSize(15);
		c.drawText(label, 10, 18, p);
		c.restore();
	}

	@Override
	protected void onDraw(final Canvas c) {
		final int cw = getWidth() / 4 - 24, ch = getHeight() / 3 - 40;
		cell(c, 0, 0, "gradient + alpha", () -> {
			p.reset(); p.setAntiAlias(true);
			p.setShader(new LinearGradient(0, 0, cw, 0, Color.BLUE, Color.GREEN, Shader.TileMode.CLAMP));
			c.drawRoundRect(new RectF(0, 0, cw, ch / 2f), 16, 16, p);
			p.setAlpha(100);
			c.drawRect(0, ch / 2f, cw, ch, p);
		});
		cell(c, 1, 0, "multiply blend", () -> {
			p.reset(); p.setAntiAlias(true);
			p.setColor(Color.rgb(255, 200, 0));
			c.drawCircle(cw * 0.4f, ch * 0.5f, ch * 0.4f, p);
			p.setColor(Color.rgb(0, 200, 255));
			p.setXfermode(new PorterDuffXfermode(PorterDuff.Mode.MULTIPLY));
			c.drawCircle(cw * 0.6f, ch * 0.5f, ch * 0.4f, p);
		});
		cell(c, 2, 0, "color matrix (gray)", () -> {
			p.reset(); p.setAntiAlias(true);
			ColorMatrix m = new ColorMatrix();
			m.setSaturation(0);
			p.setColorFilter(new ColorMatrixColorFilter(m));
			p.setShader(new LinearGradient(0, 0, cw, 0, Color.RED, Color.CYAN, Shader.TileMode.CLAMP));
			c.drawRect(0, 0, cw, ch, p);
		});
		cell(c, 3, 0, "PorterDuff tint", () -> {
			p.reset(); p.setAntiAlias(true);
			p.setColorFilter(new PorterDuffColorFilter(Color.rgb(220, 40, 120), PorterDuff.Mode.SRC_IN));
			p.setColor(Color.WHITE);
			c.drawRoundRect(new RectF(0, 0, cw, ch), 30, 30, p);
		});
		cell(c, 0, 1, "saveLayerAlpha", () -> {
			p.reset(); p.setAntiAlias(true);
			c.saveLayerAlpha(0, 0, cw, ch, 110, Canvas.ALL_SAVE_FLAG);
			p.setColor(Color.RED);
			c.drawRect(0, 0, cw * 0.65f, ch * 0.7f, p);
			p.setColor(Color.BLUE);
			c.drawRect(cw * 0.35f, ch * 0.3f, cw, ch, p);
			c.restore();
		});
		cell(c, 1, 1, "clipPath + sweep", () -> {
			p.reset(); p.setAntiAlias(true);
			Path path = new Path();
			path.addCircle(cw / 2f, ch / 2f, Math.min(cw, ch) * 0.45f, Path.Direction.CW);
			c.save();
			c.clipPath(path);
			p.setShader(new SweepGradient(cw / 2f, ch / 2f, new int[] {Color.RED, Color.YELLOW, Color.GREEN, Color.CYAN, Color.BLUE, Color.MAGENTA, Color.RED}, null));
			c.drawRect(0, 0, cw, ch, p);
			c.restore();
		});
		cell(c, 2, 1, "stroke/arc/points", () -> {
			p.reset(); p.setAntiAlias(true);
			p.setStyle(Paint.Style.STROKE);
			p.setStrokeWidth(10);
			p.setStrokeCap(Paint.Cap.ROUND);
			p.setColor(Color.rgb(20, 120, 20));
			c.drawArc(new RectF(0, 0, cw * 0.5f, ch), 30, 270, false, p);
			p.setStyle(Paint.Style.FILL);
			p.setColor(Color.rgb(200, 90, 0));
			c.drawArc(new RectF(cw * 0.5f, 0, cw, ch * 0.7f), 0, 120, true, p);
			p.setStrokeWidth(14);
			p.setColor(Color.BLACK);
			c.drawPoints(new float[] {cw * 0.6f, ch * 0.85f, cw * 0.75f, ch * 0.85f, cw * 0.9f, ch * 0.85f}, p);
		});
		cell(c, 3, 1, "bitmap + shader", () -> {
			p.reset(); p.setAntiAlias(false);
			c.drawBitmap(checker, null, new Rect(0, 0, cw / 2, ch / 2), p);
			p.setShader(new BitmapShader(checker, Shader.TileMode.REPEAT, Shader.TileMode.MIRROR));
			c.drawRect(cw / 2f, 0, cw, ch, p);
			p.setShader(null);
			c.drawBitmap(checker, 2, ch / 2f + 4, p);
		});
		cell(c, 0, 2, "drawColor(mode)", () -> {
			p.reset(); p.setAntiAlias(true);
			c.save();
			c.clipRect(0, 0, cw, ch);
			c.drawColor(Color.rgb(255, 255, 0));
			c.drawColor(Color.rgb(0, 255, 255), PorterDuff.Mode.MULTIPLY);
			c.restore();
		});
		cell(c, 1, 2, "text sizes", () -> {
			p.reset(); p.setAntiAlias(true);
			p.setColor(Color.BLACK);
			p.setTextSize(12); c.drawText("Small text 12", 0, 14, p);
			p.setTextSize(22); c.drawText("Medium 22 Wy", 0, 42, p);
			p.setTextSize(34); c.drawText("Big 34", 0, 78, p);
			p.setTextAlign(Paint.Align.RIGHT);
			p.setTextSize(18); p.setColor(Color.rgb(0, 80, 160));
			c.drawText("right-aligned", cw, ch - 6, p);
		});
		cell(c, 2, 2, "text: CJK + emoji", () -> {
			p.reset(); p.setAntiAlias(true);
			p.setColor(Color.BLACK);
			p.setTextSize(24);
			c.drawText("日本語 中文 한국어", 0, 28, p);
			c.drawText("☃ ♥ éèü Ωα", 0, 64, p);
		});
		cell(c, 3, 2, "rotate + scale", () -> {
			p.reset(); p.setAntiAlias(true);
			c.translate(cw / 2f, ch / 2f);
			for (int i = 0; i < 8; i++) {
				c.save();
				c.rotate(i * 45);
				c.scale(1f, 0.35f);
				p.setColor(Color.HSVToColor(180, new float[] {i * 45f, 1f, 1f}));
				c.drawCircle(cw * 0.22f, 0, cw * 0.18f, p);
				c.restore();
			}
		});
	}
}
