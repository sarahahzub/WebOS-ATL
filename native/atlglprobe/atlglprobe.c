#define _GNU_SOURCE
/* atlglprobe: can this TV's GL driver run ATL? Started by AppRun before an app, in its own process, with the same
 * loader, library path and LD_PRELOAD the app gets, so a driver that fails to load or crashes takes down only the
 * probe. Prints key=value lines on stdout and exits 0 when a GLES context could be made current:
 *   egl_load=ok            libEGL/libGLESv2 loaded (the program links them: a load failure never reaches main)
 *   platform=surfaceless|default   the display that initialized (or "none")
 *   egl_version=, egl_vendor=, gl_version=, gl_renderer=, gles_major=
 *   ext_surfaceless=, ext_image=, ext_dmabuf=   EGL features ATL's EGL glue uses (1/0)
 *   result=ok|no-display|no-config|no-context|no-current
 *   pixel=<rgba>           with ATL_GL_PROBE_PIXEL=1 (the manager's status check): red drawn into a texture and read
 *                          back (ff0000ff: the GPU really draws), or pixel=fbo-0x<status> when no framebuffer formed
 * It opens no window. The display is a surfaceless one (Mesa-based drivers) or else the driver's default display,
 * which on a Wayland driver connects to the TV compositor's default socket; the caller unsets WAYLAND_DISPLAY,
 * because the app's own xdgshim socket serves one client only. An alarm ends a hanging driver after 6 s (exit 3).
 * ATL_GL_PROBE_WAYLAND=1 (AppRun, once, when the check above finds no display: Mali) adds the way apps draw, in a
 * child process (a crash there leaves the lines above intact), on $WAYLAND_DISPLAY (AppRun runs a throwaway
 * xdgshim, the bridge apps use) or else LG's compositor:
 *   wl_egl_from=<library>  where wl_egl_window_create is: the TV's libwayland-egl.so.1/.so/.so.0, its libEGL.so.1 or
 *                          libmali (Mali drivers implement it themselves), as the Chromium launcher finds it
 *   wl_client_ext=, wl_display=platform|native  eglGetPlatformDisplay only when the driver lists a Wayland
 *                          platform (LG's Mali EGL 1.4 lists EGL_EXT_platform_base and returns EGL_NO_DISPLAY), else
 *                          eglGetDisplay(wl_display)
 *   wl_egl_version=, wl_egl_vendor=, wl_egl_ext=, wl_gl_version=, wl_gl_renderer=, wl_gles_major=
 *   wl_pixel=<rgba> and wl_result=ok|<the step that failed>: a window surface made current and a red pixel read back
 *   wl_swap=ok|failed, wl_rc=  one frame shown and a roundtrip (information: the decision uses wl_result)
 * Build: gcc -O2 -Wall -o atlglprobe atlglprobe.c -lEGL -lGLESv2 -lwayland-client -ldl */
#include <EGL/egl.h>
#include <wayland-client.h>
#include <dlfcn.h>
#include <ucontext.h>
#include <errno.h>
#include <sys/wait.h>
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

/* Window test diagnostics (a Mali-G31 r17p0 driver crashed in it, issue #12, and the buffered output lost where):
 * every line is flushed at once, each step is printed as wl_step=, and a crash prints wl_crash= with the signal,
 * the last step and the code address as library+offset (nearest exported name). wl_iface= lines give the
 * request and event signatures of the driver's own Wayland buffer protocols, which xdgshim must know to pass
 * their file descriptors on. */
static const char *volatile wl_cur = "start";
static void wl_step(const char *st)
{
	wl_cur = st;
	printf("wl_step=%s\n", st);
	fflush(stdout);
}

static void where(const void *a, char *out, size_t n)
{
	Dl_info di;
	if (!a || !dladdr(a, &di) || !di.dli_fname) {
		snprintf(out, n, "%p", a);
		return;
	}
	const char *lib = strrchr(di.dli_fname, '/');
	lib = lib ? lib + 1 : di.dli_fname;
	if (di.dli_sname && di.dli_saddr)
		snprintf(out, n, "%s+0x%lx (%s+0x%lx)", lib, (unsigned long)((const char *)a - (const char *)di.dli_fbase),
		         di.dli_sname, (unsigned long)((const char *)a - (const char *)di.dli_saddr));
	else
		snprintf(out, n, "%s+0x%lx", lib, (unsigned long)((const char *)a - (const char *)di.dli_fbase));
}

static void on_crash(int sig, siginfo_t *si, void *uc)
{
	char b[900], pc[300] = "?", lr[300] = "?";
#if defined(__arm__)
	const mcontext_t *m = &((ucontext_t *)uc)->uc_mcontext;
	where((void *)m->arm_pc, pc, sizeof pc);
	where((void *)(m->arm_lr & ~1UL), lr, sizeof lr);
#else
	(void)uc;
#endif
	int k = snprintf(b, sizeof b, "wl_crash=signal %d (code %d, address %p) in step %s at %s, called from %s\n", sig,
	                 si->si_code, si->si_addr, wl_cur, pc, lr);
	if (k > 0)
		write(1, b, (size_t)k < sizeof b ? (size_t)k : sizeof b - 1);
	_exit(128 + sig);
}

static void dump_iface(const char *sym)
{
	const struct wl_interface *i = dlsym(RTLD_DEFAULT, sym);
	if (!i) {
		printf("wl_iface=%s: not exported\n", sym);
		return;
	}
	char where_[300];
	where(i, where_, sizeof where_);
	printf("wl_iface=%s v%d in %s; requests", s(i->name), i->version, where_);
	for (int k = 0; k < i->method_count; k++)
		printf(" %d:%s(%s)", k, s(i->methods[k].name), s(i->methods[k].signature));
	printf("; events");
	for (int k = 0; k < i->event_count; k++)
		printf(" %d:%s(%s)", k, s(i->events[k].name), s(i->events[k].signature));
	printf("\n");
	fflush(stdout);
}

typedef EGLDisplay (*get_platform_display_fn)(EGLenum, void *, const EGLint *);

static EGLDisplay platform_display(EGLenum platform, void *native)
{
	get_platform_display_fn f = (get_platform_display_fn)eglGetProcAddress("eglGetPlatformDisplay");
	if (!f)
		f = (get_platform_display_fn)eglGetProcAddress("eglGetPlatformDisplayEXT");
	return f ? f(platform, native, NULL) : EGL_NO_DISPLAY;
}

#ifndef EGL_PLATFORM_WAYLAND_KHR
#define EGL_PLATFORM_WAYLAND_KHR 0x31D8
#endif

static struct wl_compositor *wl_comp;
static char wl_globals[3000];

static void on_global(void *data, struct wl_registry *reg, uint32_t name, const char *iface, uint32_t ver)
{
	(void)data;
	size_t n = strlen(wl_globals);
	snprintf(wl_globals + n, sizeof wl_globals - n, "%s%s:%u", n ? "," : "", iface, ver);
	if (!strcmp(iface, "wl_compositor"))
		wl_comp = wl_registry_bind(reg, name, &wl_compositor_interface, ver < 4 ? ver : 4);
}

static void on_global_remove(void *data, struct wl_registry *reg, uint32_t name) { (void)data, (void)reg, (void)name; }

static const struct wl_registry_listener reg_listener = {on_global, on_global_remove};

static int wl_fail(const char *step, struct wl_display *wd)
{
	printf("wl_egl_error=0x%x\n", eglGetError());
	if (wd && wl_display_get_error(wd)) {
		const struct wl_interface *iface = NULL;
		uint32_t id = 0, code = wl_display_get_protocol_error(wd, &iface, &id);
		printf("wl_display_error=%s (protocol error %u on %s %u)\n", strerror(wl_display_get_error(wd)), code,
		       iface ? iface->name : "?", id);
	}
	printf("wl_result=%s\n", step);
	fflush(stdout);
	return 1;
}

/* wl_egl_window_* from the TV's own libraries (never ATL's copy: Mali drivers keep their own struct behind it) */
typedef struct wl_egl_window *(*wl_egl_create_fn)(struct wl_surface *, int, int);
static wl_egl_create_fn find_wl_egl(void)
{
	static const char *names[] = {"libwayland-egl.so.1", "libwayland-egl.so", "libwayland-egl.so.0", "libEGL.so.1",
	                              "libmali.so.0", "libmali.so.1", "libmali.so"};
	static const char *dirs[] = {"/usr/lib", "/lib"};
	char path[256];
	for (unsigned n = 0; n < sizeof names / sizeof *names; n++)
		for (unsigned d = 0; d < 2; d++) {
			snprintf(path, sizeof path, "%s/%s", dirs[d], names[n]);
			if (access(path, R_OK))
				continue;
			void *h = dlopen(path, RTLD_NOW | RTLD_GLOBAL);
			wl_egl_create_fn f = h ? (wl_egl_create_fn)dlsym(h, "wl_egl_window_create") : NULL;
			if (f) {
				printf("wl_egl_from=%s\n", path);
				return f;
			}
		}
	printf("wl_egl_from=none\n");
	return NULL;
}

/* the window an app draws in (see the header) */
static int wayland_test(void)
{
	alarm(4);
	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_sigaction = on_crash;
	sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
	static const int sigs[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP};
	for (unsigned k = 0; k < sizeof sigs / sizeof *sigs; k++)
		sigaction(sigs[k], &sa, NULL);
	wl_step("connect");
	struct wl_display *wd = wl_display_connect(NULL);
	if (!wd) {
		printf("wl_connect=%s\n", strerror(errno));
		return wl_fail("no-connection", NULL);
	}
	struct wl_registry *reg = wl_display_get_registry(wd);
	wl_registry_add_listener(reg, &reg_listener, NULL);
	wl_display_roundtrip(wd);
	printf("wl_globals=%s\n", wl_globals);
	if (!wl_comp)
		return wl_fail("no-compositor", wd);
	wl_step("find wl_egl_window_create");
	wl_egl_create_fn create = find_wl_egl();
	if (!create)
		return wl_fail("no-wl-egl", wd);
	dump_iface("mali_buffer_sharing_interface");
	dump_iface("zwp_linux_dmabuf_v1_interface");
	dump_iface("zwp_linux_buffer_params_v1_interface");
	dump_iface("wl_drm_interface");
	wl_step("wl_egl_window_create");
	struct wl_surface *ws = wl_compositor_create_surface(wl_comp);
	struct wl_egl_window *ew = create(ws, 64, 64);
	if (!ew)
		return wl_fail("no-egl-window", wd);
	const char *cext = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
	printf("wl_client_ext=%s\n", s(cext));
	wl_step("eglInitialize");
	EGLDisplay dpy = EGL_NO_DISPLAY;
	const char *how = "native";
	if (has_ext(cext, "EGL_KHR_platform_wayland") || has_ext(cext, "EGL_EXT_platform_wayland")) {
		dpy = platform_display(EGL_PLATFORM_WAYLAND_KHR, wd);
		how = "platform";
	}
	EGLint major = 0, minor = 0;
	if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, &major, &minor)) {
		dpy = eglGetDisplay((EGLNativeDisplayType)wd);
		how = "native";
		if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, &major, &minor))
			return wl_fail("no-display", wd);
	}
	printf("wl_display=%s\nwl_egl_version=%d.%d\nwl_egl_vendor=%s\n", how, major, minor, s(eglQueryString(dpy, EGL_VENDOR)));
	printf("wl_egl_ext=%s\n", s(eglQueryString(dpy, EGL_EXTENSIONS)));
	eglBindAPI(EGL_OPENGL_ES_API);
	EGLConfig cfg;
	EGLint n = 0;
	EGLint want[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8,
	                 EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
	if (!(eglChooseConfig(dpy, want, &cfg, 1, &n) && n > 0)) {
		want[11] = 0; /* no alpha */
		if (!(eglChooseConfig(dpy, want, &cfg, 1, &n) && n > 0))
			return wl_fail("no-config", wd);
	}
	wl_step("eglCreateContext");
	EGLint ctx3[] = {EGL_CONTEXT_MAJOR_VERSION_KHR, 3, EGL_NONE};
	EGLint ctx2[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
	EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx3);
	if (ctx == EGL_NO_CONTEXT)
		ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx2);
	if (ctx == EGL_NO_CONTEXT)
		return wl_fail("no-context", wd);
	wl_step("eglCreateWindowSurface");
	EGLSurface es = eglCreateWindowSurface(dpy, cfg, (EGLNativeWindowType)ew, NULL);
	if (es == EGL_NO_SURFACE)
		return wl_fail("no-window-surface", wd);
	wl_step("eglMakeCurrent");
	if (!eglMakeCurrent(dpy, es, es, ctx))
		return wl_fail("no-current", wd);
	const char *ver = (const char *)glGetString(GL_VERSION);
	printf("wl_gl_version=%s\nwl_gl_renderer=%s\nwl_gles_major=%d\n", s(ver), s((const char *)glGetString(GL_RENDERER)),
	       ver && !strncmp(ver, "OpenGL ES ", 10) ? atoi(ver + 10) : 0);
	fflush(stdout);
	wl_step("glClear, glReadPixels");
	glClearColor(1, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	unsigned char px[4] = {0, 0, 0, 0};
	glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
	printf("wl_pixel=%02x%02x%02x%02x\n", px[0], px[1], px[2], px[3]);
	if (px[0] < 0xf0 || px[1] > 0x10 || px[2] > 0x10)
		return wl_fail("no-draw", wd);
	printf("wl_result=ok\n");
	eglSwapInterval(dpy, 0);
	wl_step("eglSwapBuffers");
	int swapped = eglSwapBuffers(dpy, es);
	wl_step("roundtrip after the swap");
	swapped = swapped && wl_display_roundtrip(wd) >= 0;
	printf("wl_swap=%s\n", swapped ? "ok" : "failed");
	if (!swapped && wl_display_get_error(wd))
		printf("wl_display_error=%s\n", strerror(wl_display_get_error(wd)));
	wl_step("done");
	return 0;
}

static void run_wayland_test(void)
{
	fflush(stdout);
	pid_t p = fork();
	if (p == 0)
		_exit(wayland_test());
	int st = 0;
	if (p > 0 && waitpid(p, &st, 0) == p)
		printf("wl_rc=%d\n", WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st));
}

int main(void)
{
	signal(SIGALRM, on_alarm);
	alarm(6);
	setvbuf(stdout, NULL, _IOLBF, 0);
	printf("egl_load=ok\n");
	if (getenv("ATL_GL_PROBE_WAYLAND") && !strcmp(getenv("ATL_GL_PROBE_WAYLAND"), "1")) {
		run_wayland_test(); /* first: the checks below may end main early */
		alarm(5); /* AppRun's outer timeout is 10 s */
	}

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
	if (getenv("ATL_GL_PROBE_PIXEL")) { /* the manager's status check: draw red into a texture and read it back */
		GLuint tex = 0, fbo = 0;
		unsigned char px[4] = {0, 0, 0, 0};
		fflush(stdout);
		glGenTextures(1, &tex);
		glBindTexture(GL_TEXTURE_2D, tex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glGenFramebuffers(1, &fbo);
		glBindFramebuffer(GL_FRAMEBUFFER, fbo);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
		GLenum fb = glCheckFramebufferStatus(GL_FRAMEBUFFER);
		if (fb == GL_FRAMEBUFFER_COMPLETE) {
			glViewport(0, 0, 4, 4);
			glClearColor(1, 0, 0, 1);
			glClear(GL_COLOR_BUFFER_BIT);
			glReadPixels(1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
			printf("pixel=%02x%02x%02x%02x\n", px[0], px[1], px[2], px[3]);
		} else
			printf("pixel=fbo-0x%x\n", fb);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glDeleteFramebuffers(1, &fbo);
		glDeleteTextures(1, &tex);
	}
	eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	eglDestroyContext(dpy, ctx);
	if (surf != EGL_NO_SURFACE)
		eglDestroySurface(dpy, surf);
	/* no eglTerminate: some drivers crash in it, and the process ends here anyway */
	printf("result=ok\n");
	return 0;
}
