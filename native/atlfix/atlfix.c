/* atlfix.so: LD_PRELOAD helper for the ATL AppImage on LG webOS (aarch64; atlfix32.so for the 32-bit runtime).
 * Loaded by atld for every app.
 *
 * 1. PulseAudio (pafix): LG's webOS PulseAudio 15 server expects ONE EXTRA trailing boolean in
 *    PA_COMMAND_CREATE_PLAYBACK_STREAM. LG's own libpulse sends it ("... 42 00 30" = proplist end, u32 0,
 *    bool false); upstream libpulse 17 in the AppImage does not, so the server's tagstruct parser fails and it
 *    drops the client ("PulseAudio: Unable to create stream: Connection terminated" -> ALSA EIO -> AudioTrack
 *    writes fail -> ExoPlayer's audio clock never advances -> video frozen on the first frame).
 *    We interpose pa_pstream_send_tagstruct_with_creds() (libpulse -> libpulsecommon via PLT) and append it.
 *    ATLFIX_NOPA=1 disables, ATLFIX_LOG=1 logs.
 * 2. stdout line buffering: ATL logs a lot with printf(); stdout is a file (app.log), so it was block buffered
 *    and the last few KB before a native crash were lost. ATLFIX_STDOUT=full keeps block buffering.
 * 3. Native crash report: SIGSEGV/SIGBUS/SIGILL/SIGFPE/SIGABRT handler that prints thread, fault address,
 *    pc/lr with symbol (dladdr) and a frame-pointer backtrace to stderr, then re-raises with the default action.
 *    ART's libsigchain keeps it as the "user" handler and only calls it for faults ART itself doesn't handle
 *    (implicit null checks / stack overflow stay with ART).  ATLFIX_NOCRASH=1 disables.
 * 4. EGL 1.5 fallback for EGL 1.4 drivers: defines eglGetPlatformDisplay /
 *    eglCreateImage / eglDestroyImage, delegating to the real 1.5 entry when the
 *    loaded libEGL has one, else falling back to the EGL 1.4 equivalent.
 * 5. getpwuid fallback for app uids: ART aborts at startup when the app uid
 *    has no /etc/passwd entry (webOS 6.0 and 10.3.1 twins); synthesise a
 *    minimal entry for app uids (>= 1000) missing from passwd.
 *    ATLFIX_NOPWUID=1 disables.
 * 6. FILE buffers for old-NDK stdio macros (ATLFIX_NOFILEBUF=1 disables).
 * 7. glMapBufferOES NULL -> glMapBufferRange (ATLFIX_NOGLMAP=1 disables).
 * 8. ATLFIX_EGL_ALPHA=1: eglChooseConfig asks for alpha, so GLSurfaceView frames can be shared with GTK on PowerVR.
 * 9. eglTerminate is a no-op (the app's display is GTK's); ATLFIX_EGLTERM=1 passes it on.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <link.h>
#include <pwd.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <ucontext.h>
#include <unistd.h>

#define EXPORT __attribute__((visibility("default")))

/* ---------------------------------------------------------------- 1. PulseAudio */
typedef struct pa_pstream pa_pstream;
typedef struct pa_tagstruct pa_tagstruct;
#define PA_COMMAND_CREATE_PLAYBACK_STREAM 3

static void (*real_send)(pa_pstream *, pa_tagstruct *, const void *);
static const uint8_t *(*ts_data)(pa_tagstruct *, size_t *);
static void (*ts_put_boolean)(pa_tagstruct *, int);
static int pa_off = -1, logit;

/* libpulse is usually not in the global scope: ALSA dlopen()s its pulse plugin (and so libpulse/libpulsecommon)
 * RTLD_LOCAL, so dlsym(RTLD_NEXT) finds nothing. Locate the loaded libpulsecommon-*.so by name instead. */
static int find_pulsecommon(struct dl_phdr_info *info, size_t size, void *out)
{
	const char *n = info->dlpi_name ? strrchr(info->dlpi_name, '/') : NULL;
	n = n ? n + 1 : info->dlpi_name;
	if (n && !strncmp(n, "libpulsecommon", 14)) {
		*(void **)out = dlopen(info->dlpi_name, RTLD_NOW | RTLD_NOLOAD);
		return *(void **)out != NULL;
	}
	return 0;
}

static void *pa_sym(void *h, const char *name)
{
	void *s = h ? dlsym(h, name) : NULL;
	return s ? s : dlsym(RTLD_NEXT, name);
}

EXPORT void pa_pstream_send_tagstruct_with_creds(pa_pstream *p, pa_tagstruct *t, const void *creds)
{
	if (!real_send) {
		void *h = NULL;
		dl_iterate_phdr(find_pulsecommon, &h);
		real_send = pa_sym(h, "pa_pstream_send_tagstruct_with_creds");
		ts_data = pa_sym(h, "pa_tagstruct_data");
		ts_put_boolean = pa_sym(h, "pa_tagstruct_put_boolean");
		pa_off = getenv("ATLFIX_NOPA") != NULL || !ts_data || !ts_put_boolean;
		if (logit || !real_send)
			fprintf(stderr, "atlfix: libpulsecommon %p send %p data %p putb %p\n", h, (void *)real_send, (void *)ts_data, (void *)ts_put_boolean);
		if (!real_send)
			abort(); /* cannot happen: we were called from libpulse, so libpulsecommon is loaded */
	}
	if (!pa_off) {
		size_t n = 0;
		const uint8_t *d = ts_data(t, &n);
		/* every command starts with PA_TAG_U32 'L' + big-endian command */
		if (n >= 5 && d[0] == 'L' && ((uint32_t)d[1] << 24 | (uint32_t)d[2] << 16 | (uint32_t)d[3] << 8 | d[4]) == PA_COMMAND_CREATE_PLAYBACK_STREAM) {
			ts_put_boolean(t, 0);
			if (logit)
				fprintf(stderr, "atlfix: CREATE_PLAYBACK_STREAM +bool (%zu bytes)\n", n);
		}
	}
	real_send(p, t, creds);
}

/* ---------------------------------------------------------------- 4. EGL 1.5 fallback for EGL 1.4 drivers
 * Old LG drivers (webOS 4.0's libEGL.so.1.1.0) implement EGL 1.4 only: they lack
 * eglGetPlatformDisplay / eglCreateImage / eglDestroyImage, which ATL's
 * libandroid.so.0 references directly (lazy binding dies with "symbol lookup
 * error" the first time one is called). This preload defines them and delegates
 * to the real 1.5 entry point when the loaded libEGL has one (RTLD_NEXT finds
 * the DT_NEEDED libEGL, which loads after any LD_PRELOAD object), else falls
 * back to the EGL 1.4 equivalent: eglGetDisplay for eglGetPlatformDisplay,
 * eglCreateImageKHR / eglDestroyImageKHR for the image pair. No app names, no
 * driver names: any process hitting a missing EGL 1.5 entry on an EGL 1.4
 * driver gets the fallback; on a 1.5 driver the real symbol is used verbatim.
 * EGL types are spelled out (no <EGL/egl.h> in the stretch sysroot). */
typedef void *EGLDisplay, *EGLConfig, *EGLSurface, *EGLContext, *EGLImage;
typedef int EGLint;
typedef unsigned int EGLBoolean, EGLenum;
#define EGL_NO_DISPLAY ((EGLDisplay)0)
#define EGL_NO_IMAGE ((EGLImage)0)

static void *egl15_sym(const char *name)
{
	void *s = dlsym(RTLD_NEXT, name);
	if (logit)
		fprintf(stderr, "atlfix: egl %s -> %p\n", name, s);
	return s;
}

EXPORT EGLDisplay eglGetPlatformDisplay(EGLenum platform, void *native_display, const EGLint *attrib_list)
{
	typedef EGLDisplay (*fn_t)(EGLenum, void *, const EGLint *);
	static fn_t real;
	if (!real)
		real = (fn_t)egl15_sym("eglGetPlatformDisplay");
	if (real)
		return real(platform, native_display, attrib_list);
	/* EGL 1.4 driver: the platform display is the native display. */
	typedef EGLDisplay (*gd_t)(void *);
	static gd_t gd;
	if (!gd)
		gd = (gd_t)egl15_sym("eglGetDisplay");
	if (!gd)
		return EGL_NO_DISPLAY;
	if (logit)
		fprintf(stderr, "atlfix: eglGetPlatformDisplay(%#x) -> eglGetDisplay fallback\n", platform);
	return gd(native_display);
}

EXPORT EGLImage eglCreateImage(EGLDisplay dpy, EGLContext ctx, EGLenum target, void *buffer, const EGLint *attrib_list)
{
	typedef EGLImage (*fn_t)(EGLDisplay, EGLContext, EGLenum, void *, const EGLint *);
	static fn_t real, khr;
	if (!real)
		real = (fn_t)egl15_sym("eglCreateImage");
	if (real)
		return real(dpy, ctx, target, buffer, attrib_list);
	if (!khr)
		khr = (fn_t)egl15_sym("eglCreateImageKHR");
	if (!khr)
		return EGL_NO_IMAGE;
	if (logit)
		fprintf(stderr, "atlfix: eglCreateImage -> eglCreateImageKHR fallback\n");
	return khr(dpy, ctx, target, buffer, attrib_list);
}

EXPORT EGLBoolean eglDestroyImage(EGLDisplay dpy, EGLImage image)
{
	typedef EGLBoolean (*fn_t)(EGLDisplay, EGLImage);
	static fn_t real, khr;
	if (!real)
		real = (fn_t)egl15_sym("eglDestroyImage");
	if (real)
		return real(dpy, image);
	if (!khr)
		khr = (fn_t)egl15_sym("eglDestroyImageKHR");
	if (!khr)
		return 0;
	if (logit)
		fprintf(stderr, "atlfix: eglDestroyImage -> eglDestroyImageKHR fallback\n");
	return khr(dpy, image);
}

/* ---------------------------------------------------------------- 5. getpwuid fallback for app uids
 * ART's System.<clinit> calls getpwuid(getuid()) and aborts ("getpwuid_r failed:
 * errno 0") when the calling uid has no /etc/passwd entry. webOS jails each app
 * to its own uid; the TV's SAM creates a passwd entry for it at install, but the
 * twin's fake SAM does not (it invents uids 6000-8999), so every ART process on
 * such a system dies at startup before any app code runs — on the webOS 6.0 twin
 * both 165 and 539 died rc 139 this way, and the same abort fires on 10.3.1
 * twins. This preload interposes getpwuid/getpwuid_r and, only when the real
 * lookup fails, synthesises a minimal entry for the uid (name "atlapp<uid>",
 * home "/tmp", shell "/bin/false", gid 5000 = the SAM jail gid). No app names,
 * no uid list: any app uid (>= 1000; system uids must resolve natively) missing
 * from passwd gets the same treatment; uids that resolve natively are returned
 * verbatim. ATLFIX_NOPWUID=1 disables. */
static struct passwd pw_fallback;
static char pw_fallback_name[32];

static struct passwd *pw_synthesize(uid_t uid, struct passwd *pwd, char *buf, size_t buflen)
{
	char name[32];
	snprintf(name, sizeof name, "atlapp%u", (unsigned)uid);
	if (buf) {
		if (buflen < strlen(name) + 1)
			return NULL;
		strcpy(buf, name);
		pwd->pw_name = buf;
	} else {
		strcpy(pw_fallback_name, name);
		pwd = &pw_fallback;
		pwd->pw_name = pw_fallback_name;
	}
	pwd->pw_passwd = (char *)"x";
	pwd->pw_uid = uid;
	pwd->pw_gid = 5000;
	pwd->pw_gecos = (char *)"";
	pwd->pw_dir = (char *)"/tmp";
	pwd->pw_shell = (char *)"/bin/false";
	if (logit)
		fprintf(stderr, "atlfix: getpwuid(%u) missing from passwd -> synthesized %s\n", (unsigned)uid, pwd->pw_name);
	return pwd;
}

EXPORT struct passwd *getpwuid(uid_t uid)
{
	typedef struct passwd *(*fn_t)(uid_t);
	static fn_t real;
	struct passwd *p;
	if (!real)
		real = (fn_t)dlsym(RTLD_NEXT, "getpwuid");
	p = real ? real(uid) : NULL;
	if (p)
		return p;
	if (uid < 1000 || getenv("ATLFIX_NOPWUID"))
		return NULL;
	return pw_synthesize(uid, NULL, NULL, 0);
}

EXPORT int getpwuid_r(uid_t uid, struct passwd *pwd, char *buf, size_t buflen, struct passwd **result)
{
	typedef int (*fn_t)(uid_t, struct passwd *, char *, size_t, struct passwd **);
	static fn_t real;
	int rc;
	if (!real)
		real = (fn_t)dlsym(RTLD_NEXT, "getpwuid_r");
	rc = real ? real(uid, pwd, buf, buflen, result) : ENOENT;
	if (rc == 0 && *result)
		return 0; /* found natively */
	if (rc != 0 && rc != ENOENT)
		return rc; /* a real error (e.g. ERANGE): do not mask it */
	if (uid < 1000 || getenv("ATLFIX_NOPWUID"))
		return rc;
	if (!pw_synthesize(uid, pwd, buf, buflen))
		return ERANGE;
	*result = pwd;
	return 0;
}

/* ---------------------------------------------------------------- 3. crash report */
static int safe_read(uintptr_t addr, void *out, size_t n)
{
	struct iovec l = { out, n }, r = { (void *)addr, n };
	return syscall(SYS_process_vm_readv, getpid(), &l, 1, &r, 1, 0) == (ssize_t)n;
}

static void put(const char *s) { (void)!write(2, s, strlen(s)); }

static void sym(const char *tag, uintptr_t a)
{
	char b[512];
	Dl_info i;
	if (a && dladdr((void *)a, &i) && i.dli_fname) {
		const char *f = strrchr(i.dli_fname, '/');
		snprintf(b, sizeof b, "atlfix:   %s %#lx %s+%#lx (%s+%#lx)\n", tag, (unsigned long)a, f ? f + 1 : i.dli_fname,
		         (unsigned long)(a - (uintptr_t)i.dli_fbase), i.dli_sname ? i.dli_sname : "?",
		         i.dli_saddr ? (unsigned long)(a - (uintptr_t)i.dli_saddr) : 0UL);
	} else {
		snprintf(b, sizeof b, "atlfix:   %s %#lx ?\n", tag, (unsigned long)a);
	}
	put(b);
}

static void crash(int sig, siginfo_t *si, void *ucv)
{
	char b[256], name[17] = { 0 };
	prctl(PR_GET_NAME, name);
	snprintf(b, sizeof b, "\natlfix: FATAL signal %d (%s) code %d addr %p tid %ld \"%s\"\n", sig, strsignal(sig), si->si_code,
	         si->si_addr, (long)syscall(SYS_gettid), name);
	put(b);
#ifdef __aarch64__
	ucontext_t *uc = ucv;
	uintptr_t pc = uc->uc_mcontext.pc, lr = uc->uc_mcontext.regs[30], fp = uc->uc_mcontext.regs[29];
	sym("pc", pc);
	sym("lr", lr);
	for (int i = 0; i < 40 && fp; i++) {
		uintptr_t f[2];
		if ((fp & 7) || !safe_read(fp, f, sizeof f))
			break;
		snprintf(b, sizeof b, "#%02d", i);
		sym(b, f[1]);
		if (f[0] <= fp)
			break;
		fp = f[0];
	}
	for (int r = 0; r < 31; r += 4) {
		snprintf(b, sizeof b, "atlfix:   x%-2d %016llx %016llx %016llx %016llx\n", r, uc->uc_mcontext.regs[r],
		         r + 1 < 31 ? uc->uc_mcontext.regs[r + 1] : 0, r + 2 < 31 ? uc->uc_mcontext.regs[r + 2] : 0,
		         r + 3 < 31 ? uc->uc_mcontext.regs[r + 3] : 0);
		put(b);
	}
#elif defined(__arm__)
	/* 32-bit runtime (runtime32): ARM-mode gcc frames keep {fp, lr} below fp ([fp-4] = caller fp, [fp] = lr);
	 * Thumb code uses r7 and is not walked (pc/lr and the registers are still printed) */
	ucontext_t *uc = ucv;
	uintptr_t pc = uc->uc_mcontext.arm_pc, lr = uc->uc_mcontext.arm_lr, fp = uc->uc_mcontext.arm_fp;
	sym("pc", pc);
	sym("lr", lr);
	for (int i = 0; i < 40 && fp >= 4; i++) {
		uintptr_t f[2];
		if ((fp & 3) || !safe_read(fp - 4, f, sizeof f))
			break;
		snprintf(b, sizeof b, "#%02d", i);
		sym(b, f[1]);
		if (f[0] <= fp)
			break;
		fp = f[0];
	}
	const unsigned long *r = &uc->uc_mcontext.arm_r0;
	for (int i = 0; i < 16; i += 4) {
		snprintf(b, sizeof b, "atlfix:   r%-2d %08lx %08lx %08lx %08lx\n", i, r[i], r[i + 1], r[i + 2], r[i + 3]);
		put(b);
	}
#endif
	/* default action, bypassing libsigchain's sigaction interposition. The kernel's struct sigaction with an
	 * 8-byte sa_mask and no padding before it (a uint64_t member would be padded on 32-bit ARM EABI) */
	struct { void *h; unsigned long fl; void *res; uint32_t mask[2]; } k = { SIG_DFL, 0, 0, { 0, 0 } };
	syscall(SYS_rt_sigaction, sig, &k, NULL, 8);
	syscall(SYS_tgkill, getpid(), syscall(SYS_gettid), sig);
}

/* ---------------------------------------------------------------- 6. FILE buffers for old-NDK stdio macros */
/* Android libraries built with NDK headers older than API 21 inline feof/ferror/clearerr as macros on bionic's
 * struct __sFILE: `(fp->_flags & __SERR)` and `fp->_flags &= ~(__SERR|__SEOF)` on the 16-bit field at offset 12
 * (__SEOF 0x20, __SERR 0x40). The runtime's fopen returns glibc FILEs, where offset 12 is the low half of
 * _IO_read_base, the pointer to the stdio read buffer. Such a macro clears bits of that pointer and then reads
 * "an error" whenever the buffer address has bit 0x40 set: libzip-style code (Asphalt Nitro: Gameloft's zip reader
 * opening its own APK) failed at random per open, got NULL and crashed in the caller. A buffer aligned to 128
 * bytes keeps those two bits zero for the life of the stream: the macros see "no error, no EOF" and leave the
 * pointer alone. Every FILE from fopen/fopen64/fdopen gets such a 4 KB buffer (glibc's own default size); it is
 * freed by fclose (tracked in a small hash table). ATLFIX_NOFILEBUF=1 disables. */
#define FB_SIZE 4096
#define FB_BUCKETS 256
struct fb { FILE *f; void *buf; struct fb *next; };
static struct fb *fb_tab[FB_BUCKETS];
static volatile int fb_lock;
static int fb_off = -1;
static FILE *(*real_fopen)(const char *, const char *);
static FILE *(*real_fopen64)(const char *, const char *);
static FILE *(*real_fdopen)(int, const char *);
static int (*real_fclose)(FILE *);

static void fb_acquire(void)
{
	while (__sync_lock_test_and_set(&fb_lock, 1))
		syscall(SYS_sched_yield);
}

static unsigned fb_hash(FILE *f) { return ((uintptr_t)f >> 4) % FB_BUCKETS; }

static int fb_enabled(void)
{
	if (fb_off < 0)
		fb_off = getenv("ATLFIX_NOFILEBUF") != NULL;
	return !fb_off;
}

static FILE *fb_attach(FILE *f)
{
	void *buf = NULL;
	struct fb *e;
	if (!f || !fb_enabled() || posix_memalign(&buf, 128, FB_SIZE))
		return f;
	if (setvbuf(f, buf, _IOFBF, FB_SIZE)) {
		free(buf);
		return f;
	}
	e = malloc(sizeof *e);
	if (!e)
		return f; /* the buffer stays with the stream (a small leak), still aligned */
	e->f = f;
	e->buf = buf;
	fb_acquire();
	e->next = fb_tab[fb_hash(f)];
	fb_tab[fb_hash(f)] = e;
	__sync_lock_release(&fb_lock);
	return f;
}

/* asm labels: with _FILE_OFFSET_BITS=64 (the default on newer toolchains) the headers redirect fopen to fopen64 */
EXPORT FILE *atlfix_fopen(const char *path, const char *mode) __asm__("fopen");
EXPORT FILE *atlfix_fopen(const char *path, const char *mode)
{
	if (!real_fopen)
		real_fopen = dlsym(RTLD_NEXT, "fopen");
	return fb_attach(real_fopen(path, mode));
}

EXPORT FILE *atlfix_fopen64(const char *path, const char *mode) __asm__("fopen64");
EXPORT FILE *atlfix_fopen64(const char *path, const char *mode)
{
	if (!real_fopen64)
		real_fopen64 = dlsym(RTLD_NEXT, "fopen64");
	return fb_attach(real_fopen64(path, mode));
}

EXPORT FILE *atlfix_fdopen(int fd, const char *mode) __asm__("fdopen");
EXPORT FILE *atlfix_fdopen(int fd, const char *mode)
{
	if (!real_fdopen)
		real_fdopen = dlsym(RTLD_NEXT, "fdopen");
	return fb_attach(real_fdopen(fd, mode));
}

EXPORT int atlfix_fclose(FILE *f) __asm__("fclose");
EXPORT int atlfix_fclose(FILE *f)
{
	struct fb *e = NULL, **pp;
	if (!real_fclose)
		real_fclose = dlsym(RTLD_NEXT, "fclose");
	{
		fb_acquire();
		for (pp = &fb_tab[fb_hash(f)]; *pp; pp = &(*pp)->next)
			if ((*pp)->f == f) {
				e = *pp;
				*pp = e->next;
				break;
			}
		__sync_lock_release(&fb_lock);
	}
	int r = real_fclose(f);
	if (e) {
		free(e->buf);
		free(e);
	}
	return r;
}

/* ---------------------------------------------------------------- 7. glMapBufferOES fallback */
/* Android games map vertex buffers with glMapBufferOES (GL_OES_mapbuffer). The TV's GLES 3.x driver may return NULL
 * for it (Asphalt Nitro dies writing through the NULL pointer); every GLES 3 driver has the core glMapBufferRange.
 * When the real call returns NULL, retry with glMapBufferRange over the whole buffer. ATLFIX_LOG=1 logs the first
 * calls, ATLFIX_NOGLMAP=1 disables. */
#define GL_BUFFER_SIZE 0x8764
#define GL_READ_ONLY_OES 0x88B8
#define GL_WRITE_ONLY_OES 0x88B9
EXPORT void *atlfix_glMapBufferOES(unsigned target, unsigned access) __asm__("glMapBufferOES");
EXPORT void *atlfix_glMapBufferOES(unsigned target, unsigned access)
{
	static void *(*real)(unsigned, unsigned);
	static void *(*range)(unsigned, long, long, unsigned);
	static void (*getbp)(unsigned, unsigned, int *);
	static unsigned (*geterr)(void);
	static int calls, resolved;
	if (!resolved) {
		real = dlsym(RTLD_NEXT, "glMapBufferOES");
		range = dlsym(RTLD_DEFAULT, "glMapBufferRange");
		getbp = dlsym(RTLD_DEFAULT, "glGetBufferParameteriv");
		geterr = dlsym(RTLD_DEFAULT, "glGetError");
		resolved = 1;
	}
	void *p = real ? real(target, access) : NULL;
	unsigned err = p || !geterr ? 0 : geterr();
	int size = 0, fell = 0;
	if (!p && !getenv("ATLFIX_NOGLMAP") && range && getbp) {
		getbp(target, GL_BUFFER_SIZE, &size);
		if (size > 0) {
			p = range(target, 0, size, access == GL_READ_ONLY_OES ? 1 : access == GL_WRITE_ONLY_OES ? 2 : 3);
			fell = 1;
		}
	}
	if ((logit && calls < 40) || (!p && calls < 8)) {
		fprintf(stderr, "atlfix: glMapBufferOES(target 0x%x, access 0x%x) real %s (glGetError 0x%x) size %d -> %p%s\n", target, access,
		        fell ? "NULL" : "ok", err, size, p, fell ? " via glMapBufferRange" : "");
		calls++;
	}
	return p;
}

/* ---------------------------------------------------------------- 8. EGL configs with alpha (test, off by default) */
/* ATL draws a GLSurfaceView into its own textures: GL_RGBA when the app's EGL config has alpha, else GL_RGB. The
 * TV's PowerVR driver cannot share an RGB (24-bit) texture as an EGLImage ("PVRDRIBufferCreateWithModifiers: No valid
 * modifiers in list"), so frames of no-alpha apps (Asphalt Nitro: RGB565) go through glReadPixels. ATLFIX_EGL_ALPHA=1
 * asks eglChooseConfig for 8 bits of alpha (falls back to the app's list when nothing matches). */
#define EGL_ALPHA_SIZE_ 0x3021
#define EGL_NONE_ 0x3038
EXPORT unsigned atlfix_eglChooseConfig(void *dpy, const int *attr, void **configs, int size, int *num) __asm__("eglChooseConfig");
EXPORT unsigned atlfix_eglChooseConfig(void *dpy, const int *attr, void **configs, int size, int *num)
{
	static unsigned (*real)(void *, const int *, void **, int, int *);
	if (!real)
		real = (unsigned (*)(void *, const int *, void **, int, int *))dlsym(RTLD_NEXT, "eglChooseConfig");
	if (!real)
		return 0;
	const char *e = getenv("ATLFIX_EGL_ALPHA");
	if (!e || !*e || *e == '0')
		return real(dpy, attr, configs, size, num);
	int n = 0;
	while (attr && attr[n] != EGL_NONE_)
		n += 2;
	int *a = malloc((n + 3) * sizeof(int)), found = 0;
	if (!a)
		return real(dpy, attr, configs, size, num);
	for (int i = 0; i < n; i += 2) {
		a[i] = attr[i];
		a[i + 1] = attr[i + 1];
		if (attr[i] == EGL_ALPHA_SIZE_) {
			found = 1;
			if (a[i + 1] < 8)
				a[i + 1] = 8;
		}
	}
	if (!found) {
		a[n++] = EGL_ALPHA_SIZE_;
		a[n++] = 8;
	}
	a[n] = EGL_NONE_;
	int got = 0;
	unsigned r = real(dpy, a, configs, size, &got);
	free(a);
	fprintf(stderr, "atlfix: eglChooseConfig with alpha 8: %s, %d configs%s\n", r ? "ok" : "failed", got,
	        r && got ? "" : " -> the app's own list");
	if (!r || !got)
		return real(dpy, attr, configs, size, num);
	if (num)
		*num = got;
	return r;
}

/* ---------------------------------------------------------------- 9. eglTerminate of the shared display */
/* ATL gives an app's eglGetDisplay(EGL_DEFAULT_DISPLAY) GTK's own Wayland EGLDisplay. An app that calls the native
 * eglTerminate (Asphalt Nitro, twice while it probes EGL at start) then destroyed GTK's GL contexts too:
 * "gdk_gl_context_make_current() failed", libepoxy aborted ("Couldn't find current GLX or EGL context") or the frames
 * fell back to glReadPixels. eglTerminate is a no-op, as ATL's Java EGL10.eglTerminate already is (GTK reaches the
 * real one through libepoxy's own handle). ATLFIX_EGLTERM=1 passes the call to the driver again. */
EXPORT unsigned atlfix_eglTerminate(void *dpy) __asm__("eglTerminate");
EXPORT unsigned atlfix_eglTerminate(void *dpy)
{
	static unsigned (*real)(void *);
	static int calls;
	if (!real)
		real = (unsigned (*)(void *))dlsym(RTLD_NEXT, "eglTerminate");
	const char *e = getenv("ATLFIX_EGLTERM");
	int pass = e && *e && *e != '0';
	if (calls++ < 4)
		fprintf(stderr, "atlfix: eglTerminate(%p)%s\n", dpy, pass ? "" : " ignored (the display is GTK's)");
	if (!pass)
		return 1;
	return real ? real(dpy) : 0;
}

__attribute__((constructor)) static void init(void)
{
	logit = getenv("ATLFIX_LOG") != NULL;
	const char *so = getenv("ATLFIX_STDOUT");
	if (!so || strcmp(so, "full"))
		setvbuf(stdout, NULL, _IOLBF, 0);
	/* only arm the crash report in the real app process (AppRun's helpers are short-lived shells) */
	if (!getenv("ATLFIX_NOCRASH")) {
		struct sigaction sa;
		memset(&sa, 0, sizeof sa);
		sa.sa_sigaction = crash;
		sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
		static const int sigs[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
		for (unsigned i = 0; i < sizeof sigs / sizeof *sigs; i++)
			sigaction(sigs[i], &sa, NULL);
		if (getenv("ATLFIX_SELFTEST"))
			*(volatile int *)(uintptr_t)atoi(getenv("ATLFIX_SELFTEST")) = 1;
	}
}
