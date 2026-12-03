/* atlglprobe: can this TV's GL driver run ATL? Started by AppRun before an app, in its own process, with the same
 * loader, library path and LD_PRELOAD the app gets, so a driver that fails to load or crashes takes down only the
 * probe. Prints key=value lines on stdout and exits 0 when a GLES context could be made current:
 *   egl_load=ok            libEGL/libGLESv2 loaded (the program links them: a load failure never reaches main)
 *   platform=surfaceless|default   the display that initialized (or "none")
 *   egl_version=, egl_vendor=, gl_version=, gl_renderer=, gles_major=
 *   ext_surfaceless=, ext_image=, ext_dmabuf=   EGL features ATL's EGL glue uses (1/0)
 *   result=ok|no-display|no-config|no-context|no-current
 * It opens no window. The display is a surfaceless one (Mesa-based drivers) or else the driver's default display,
 * which on a Wayland driver connects to the TV compositor's default socket; the caller unsets WAYLAND_DISPLAY,
 * because the app's own xdgshim socket serves one client only. An alarm ends a hanging driver after 6 s (exit 3).
 * Build: gcc -O2 -Wall -o atlglprobe atlglprobe.c -lEGL -lGLESv2 */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef EGL_PLATFORM_SURFACELESS_MESA
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#endif
#ifndef EGL_CONTEXT_MAJOR_VERSION_KHR
#define EGL_CONTEXT_MAJOR_VERSION_KHR 0x3098
#endif

static void on_alarm(int sig)
{
	(void)sig;
	static const char m[] = "result=timeout\n";
	write(1, m, sizeof(m) - 1);
	_exit(3);
}

static int has_ext(const char *list, const char *name)
{
	if (!list)
		return 0;
	size_t n = strlen(name);
	for (const char *p = list; (p = strstr(p, name)); p += n)
		if ((p == list || p[-1] == ' ') && (p[n] == ' ' || p[n] == 0))
			return 1;
	return 0;
}

static const char *s(const char *v) { return v ? v : "?"; }

typedef EGLDisplay (*get_platform_display_fn)(EGLenum, void *, const EGLint *);

static EGLDisplay platform_display(EGLenum platform, void *native)
{
	get_platform_display_fn f = (get_platform_display_fn)eglGetProcAddress("eglGetPlatformDisplay");
	if (!f)
		f = (get_platform_display_fn)eglGetProcAddress("eglGetPlatformDisplayEXT");
	return f ? f(platform, native, NULL) : EGL_NO_DISPLAY;
}

int main(void)
{
	signal(SIGALRM, on_alarm);
	alarm(6);
	setvbuf(stdout, NULL, _IOLBF, 0);
	printf("egl_load=ok\n");

	const char *client_ext = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
	EGLDisplay dpy = EGL_NO_DISPLAY;
	EGLint major = 0, minor = 0;
	const char *platform = "none";

	/* 1. surfaceless (Mesa-based drivers: LG's PowerVR EGL) */
	if (dpy == EGL_NO_DISPLAY && has_ext(client_ext, "EGL_MESA_platform_surfaceless")) {
		dpy = platform_display(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY);
		if (dpy != EGL_NO_DISPLAY && eglInitialize(dpy, &major, &minor))
			platform = "surfaceless";
		else
			dpy = EGL_NO_DISPLAY;
	}
	/* 2. the driver's default display */
	if (dpy == EGL_NO_DISPLAY) {
		dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
		if (dpy != EGL_NO_DISPLAY && eglInitialize(dpy, &major, &minor))
			platform = "default";
		else
			dpy = EGL_NO_DISPLAY;
	}
	printf("platform=%s\n", platform);
	if (dpy == EGL_NO_DISPLAY) {
		printf("egl_error=0x%x\nresult=no-display\n", eglGetError());
		return 1;
	}
	const char *ext = eglQueryString(dpy, EGL_EXTENSIONS);
	printf("egl_version=%d.%d\negl_vendor=%s\n", major, minor, s(eglQueryString(dpy, EGL_VENDOR)));
	int surfaceless = has_ext(ext, "EGL_KHR_surfaceless_context");
	printf("ext_surfaceless=%d\next_image=%d\next_dmabuf=%d\n", surfaceless,
	       has_ext(ext, "EGL_KHR_gl_texture_2D_image") && (has_ext(ext, "EGL_KHR_image_base") || has_ext(ext, "EGL_KHR_image")),
	       has_ext(ext, "EGL_EXT_image_dma_buf_import"));

	eglBindAPI(EGL_OPENGL_ES_API);
	EGLConfig cfg;
	EGLint n = 0;
	EGLint want3[] = {EGL_RENDERABLE_TYPE, 0x40 /* EGL_OPENGL_ES3_BIT */, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
	                  EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
	EGLint want2[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
	                  EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
	int es3_config = eglChooseConfig(dpy, want3, &cfg, 1, &n) && n > 0;
	if (!es3_config && !(eglChooseConfig(dpy, want2, &cfg, 1, &n) && n > 0)) {
		/* no pbuffer configs: any ES2 config (surfaceless contexts need no surface) */
		EGLint any[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE};
		if (!(eglChooseConfig(dpy, any, &cfg, 1, &n) && n > 0)) {
			printf("egl_error=0x%x\nresult=no-config\n", eglGetError());
			return 1;
		}
	}
	EGLint ctx3[] = {EGL_CONTEXT_MAJOR_VERSION_KHR, 3, EGL_NONE};
	EGLint ctx2[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
	EGLContext ctx = EGL_NO_CONTEXT;
	if (es3_config || major > 1 || (major == 1 && minor >= 5) || has_ext(ext, "EGL_KHR_create_context"))
		ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx3);
	if (ctx == EGL_NO_CONTEXT)
		ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx2);
	if (ctx == EGL_NO_CONTEXT) {
		printf("egl_error=0x%x\nresult=no-context\n", eglGetError());
		return 1;
	}
	EGLSurface surf = EGL_NO_SURFACE;
	int current = surfaceless && eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx);
	if (!current) {
		EGLint pb[] = {EGL_WIDTH, 4, EGL_HEIGHT, 4, EGL_NONE};
		surf = eglCreatePbufferSurface(dpy, cfg, pb);
		current = surf != EGL_NO_SURFACE && eglMakeCurrent(dpy, surf, surf, ctx);
	}
	if (!current) {
		printf("egl_error=0x%x\nresult=no-current\n", eglGetError());
		return 1;
	}
	const char *ver = (const char *)glGetString(GL_VERSION);
	int gles_major = 0;
	if (ver && !strncmp(ver, "OpenGL ES ", 10))
		gles_major = atoi(ver + 10);
	printf("gl_version=%s\ngl_renderer=%s\ngles_major=%d\n", s(ver), s((const char *)glGetString(GL_RENDERER)), gles_major);
	eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	eglDestroyContext(dpy, ctx);
	if (surf != EGL_NO_SURFACE)
		eglDestroySurface(dpy, surf);
	/* no eglTerminate: some drivers crash in it, and the process ends here anyway */
	printf("result=ok\n");
	return 0;
}
