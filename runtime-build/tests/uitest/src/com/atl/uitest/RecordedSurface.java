package com.atl.uitest;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RenderNode;
import android.opengl.GLES20;
import android.opengl.GLSurfaceView;
import android.os.Handler;
import android.util.Log;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.widget.FrameLayout;
import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.opengles.GL10;

/** Surfaces drawn into a RenderNode, where Compose puts the views it embeds. */
final class RecordedSurface implements Runnable {
	private static final int W = 600, H = 400, BAR = 80;

	/** draws its children into a node, then a bar above them */
	static final class Host extends FrameLayout {
		private final RenderNode node = new RenderNode("host");
		private final Paint bar = new Paint();

		Host(Context context) {
			super(context);
			setBackgroundColor(0xff000000);
			bar.setColor(0xffffaa00);
		}

		@Override protected void dispatchDraw(Canvas canvas) {
			node.setPosition(0, 0, getWidth(), getHeight());
			Canvas recording = node.beginRecording(getWidth(), getHeight());
			super.dispatchDraw(recording);
			node.endRecording();
			canvas.drawRenderNode(node);
			canvas.drawRect(0, getHeight() - BAR, getWidth(), getHeight(), bar);
		}
	}

	/** the upper half red, the lower half blue */
	static final class Halves implements GLSurfaceView.Renderer {
		private int width, height;

		@Override public void onSurfaceCreated(GL10 gl, EGLConfig config) {}

		@Override public void onSurfaceChanged(GL10 gl, int w, int h) {
			width = w;
			height = h;
		}

		@Override public void onDrawFrame(GL10 gl) {
			GLES20.glDisable(GLES20.GL_SCISSOR_TEST);
			GLES20.glClearColor(0, 0, 1, 1);
			GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT);
			GLES20.glEnable(GLES20.GL_SCISSOR_TEST);
			GLES20.glScissor(0, height / 2, width, height - height / 2);
			GLES20.glClearColor(1, 0, 0, 1);
			GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT);
		}
	}

	private final MainActivity activity;
	private final SurfaceView surface;
	private Handler handler;
	private int step;

	RecordedSurface(MainActivity activity) {
		this.activity = activity;
		surface = new SurfaceView(activity);
	}

	private void add(View view, int x) {
		Host host = new Host(activity);
		host.addView(view, new FrameLayout.LayoutParams(W, H));
		activity.root.addView(host, activity.at(x, 40, W, H));
	}

	void start(Handler handler) {
		this.handler = handler;
		add(surface, 0);
		activity.tile("recorded-surface-second-frame", 0, 40, W, H - BAR, 0x22cc66);
		activity.tile("drawn-above-surface", 0, 40 + H - BAR, W, BAR, 0xffaa00);
		handler.postDelayed(this, 1500);
	}

	void startOpenGl(Handler handler) {
		GLSurfaceView gl = new GLSurfaceView(activity);
		gl.setEGLContextClientVersion(2);
		gl.setRenderer(new Halves());
		add(gl, 0);
		activity.tile("recorded-opengl-top", 0, 40, W, H / 2, 0xff0000);
		activity.tile("recorded-opengl-bottom", 0, 40 + H / 2, W, H / 2 - BAR, 0x0000ff);
		handler.postDelayed(new MainActivity.Step(activity, 99), 3000);
	}

	@Override public void run() {
		if (step == 2) {
			Log.i(MainActivity.T, "READY");
			return;
		}
		SurfaceHolder holder = surface.getHolder();
		Canvas canvas = holder.lockCanvas();
		if (canvas != null) {
			canvas.drawColor(step == 0 ? 0xffcc2222 : 0xff22cc66);
			holder.unlockCanvasAndPost(canvas);
		}
		step++;
		handler.postDelayed(this, 1000);
	}
}
