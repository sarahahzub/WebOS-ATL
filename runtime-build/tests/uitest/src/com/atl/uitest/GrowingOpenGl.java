package com.atl.uitest;

import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.opengl.GLES20;
import android.os.Handler;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.widget.FrameLayout;

/** A view that grows while a thread draws into its one EGL surface, as a player going to full screen: the buffers follow. */
final class GrowingOpenGl implements SurfaceHolder.Callback, Runnable {
	private static final int W = 800, H = 600;

	private final MainActivity activity;
	private final SurfaceView view;
	private volatile int width, height;
	private Handler handler;
	private Thread thread;

	GrowingOpenGl(MainActivity activity) {
		this.activity = activity;
		view = new SurfaceView(activity);
	}

	/** makes the view as large as the tiles expect it */
	static final class Grow implements Runnable {
		private final SurfaceView view;

		Grow(SurfaceView view) {
			this.view = view;
		}

		@Override public void run() {
			FrameLayout.LayoutParams p = (FrameLayout.LayoutParams)view.getLayoutParams();
			p.width = W;
			p.height = H;
			view.setLayoutParams(p);
		}
	}

	void start(Handler handler) {
		this.handler = handler;
		activity.root.addView(view, activity.at(0, 40, W / 4, H / 4));
		view.getHolder().addCallback(this);
		activity.tile("grown-top-left", 0, 40, W / 2, H / 2, 0xff0000);
		activity.tile("grown-top-right", W / 2, 40, W / 2, H / 2, 0x00ff00);
		activity.tile("grown-bottom-left", 0, 40 + H / 2, W / 2, H / 2, 0x0000ff);
		activity.tile("grown-bottom-right", W / 2, 40 + H / 2, W / 2, H / 2, 0xffff00);
	}

	@Override public void surfaceCreated(SurfaceHolder holder) {}

	@Override public void surfaceDestroyed(SurfaceHolder holder) {}

	@Override public void surfaceChanged(SurfaceHolder holder, int format, int w, int h) {
		width = w;
		height = h;
		if (thread == null) {
			thread = new Thread(this, "growing-opengl");
			thread.start();
		}
	}

	private static void fill(int x, int y, int w, int h, float r, float g, float b) {
		GLES20.glScissor(x, y, w, h);
		GLES20.glClearColor(r, g, b, 1);
		GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT | GLES20.GL_DEPTH_BUFFER_BIT);
	}

	@Override public void run() {
		EGLDisplay display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY);
		EGL14.eglInitialize(display, new int[1], 0, new int[1], 0);
		EGLConfig[] configs = new EGLConfig[1];
		EGL14.eglChooseConfig(display, new int[] {EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT, EGL14.EGL_RED_SIZE, 8,
				EGL14.EGL_DEPTH_SIZE, 16, EGL14.EGL_NONE}, 0, configs, 0, 1, new int[1], 0);
		EGLContext context = EGL14.eglCreateContext(display, configs[0], EGL14.EGL_NO_CONTEXT,
				new int[] {EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE}, 0);
		EGLSurface surface = EGL14.eglCreateWindowSurface(display, configs[0], view.getHolder().getSurface(), new int[] {EGL14.EGL_NONE}, 0);
		EGL14.eglMakeCurrent(display, surface, surface, context);
		GLES20.glEnable(GLES20.GL_SCISSOR_TEST);
		for (int i = 0; i < 500; i++) {
			int w = width, h = height;
			fill(0, h / 2, w / 2, h - h / 2, 1, 0, 0);
			fill(w / 2, h / 2, w - w / 2, h - h / 2, 0, 1, 0);
			fill(0, 0, w / 2, h / 2, 0, 0, 1);
			fill(w / 2, 0, w - w / 2, h / 2, 1, 1, 0);
			EGL14.eglSwapBuffers(display, surface);
			if (i == 30) {
				handler.post(new Grow(view));
				handler.postDelayed(new MainActivity.Step(activity, 99), 1500);
			}
			try {
				Thread.sleep(16);
			} catch (InterruptedException e) {
				return;
			}
		}
	}
}
