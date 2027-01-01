/* atlvdec: 32-bit webOS helper that feeds compressed video from ATL (64-bit) to the TV's hardware
 * decoder through libNDL_directmedia (API v2, webOS 5+; same calls as ss4s "ndl-webos5").
 *
 *   atlvdec <socket-path>        env: APPID (webOS app id for NDL_DirectMediaInit), ATL_NDL_LIB (override lib)
 *     ATLVDEC_SDL=0|1|2  NDL's impl calls SDL_webOSCreateExportedWindow() and needs a live SDL video device
 *                        and window: 2 (default) SDL_Init(VIDEO) + fullscreen transparent SDL window (Load fails
 *                        with -1 without a window), 1 SDL_Init only, 0 no SDL
 *     ATLVDEC_EARLY=1    set up SDL at startup instead of at the first OPEN (default 1: the wrapper starts the
 *                        helper before the app window, so the app window stays on top and keeps the focus)
 *     ATLVDEC_WINID=<id> NDL_DirectMediaSetWindowId(<id>) before load (exported window owned by someone else)
 *     ATLVDEC_WINID_FILE=<f> same, id read from <f> (xdgshim XDGSHIM_EXPORT=<f> exports the ATL window); also
 *                        makes NDL's SDL_webOSCreateExportedWindow() return that id (ATL-window binding, see below;
 *                        ATLVDEC_OWNWIN=1 = old behaviour) and NDL init waits for the first OPEN
 *     ATLVDEC_LINGER=<s> keep the decoder loaded <s> seconds after CLOSE (default 3) for a codec re-create
 *     ATLVDEC_PACE=0     feed at once instead of at the AVD_DUE time (NDL is in low-delay/game mode on the TV: a
 *                        frame is shown as soon as it is decoded, so the feed time is the display time)
 *     ATLVDEC_SMOOTH=0   feed at ExoPlayer's due times as given (default: steady frame grid, see smooth_due)
 *     ATLVDEC_LEAD_MS=<n> feed this long before the due time (default 15: decode latency)
 *     ATLVDEC_FULL_RECT="x y w h" use this rect when ATL asks for the full plane 0,0 1920x1080 (on the exported
 *                        ATL window a full-size SetArea after a smaller one is not applied by the compositor)
 *
 *     ATLVDEC_BACKEND=auto|starfish|ndl  decoder for ATL clients that can feed ahead (proto.h protocol 2): auto
 *                        (default) = Starfish (sf.c: LG's StarfishMediaAPIs, frames presented by pts at the declared
 *                        frame rate on the exported ATL window) when libplayerAPIs is there, the ATL window is
 *                        exported (ATLVDEC_WINID_FILE) and the TV reports the codec, else NDL; ndl = always NDL
 *                        (release-time feeding, the behaviour before protocol 2); starfish = fail instead of NDL.
 *                        Clients of protocol 1 (ATL runtime 0.1.0) always get NDL.
 *
 * Serves one stream at a time (a new connection replaces the current one). Protocol: proto.h.
 * Built with -DNDL_STUB it links ndl_stub.c (logs the calls) instead of dlopen-ing the TV library, and with
 * -DSF_STUB sf_stub.c instead of libplayerAPIs. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "caps.h"
#include "proto.h"
#include "tg_vm.h"
#include "ssguard.h"
#include "sf.h"

/* NDL_directmedia v2 types (layout from ss4s / webos-userland NDL_directmedia_types.h) */
typedef struct {
	struct {
		int width;
		int height;
		int type; /* 1 = H264, 2 = H265 */
		int unknown1;
	} video;
	union {
		int type; /* 0 = no audio */
		char padding[32];
	} audio;
} ndl_info_t;

typedef void (*ndl_load_cb)(int type, long long num, const char *str);
typedef void (*ndl_release_cb)(const char *type);

static int (*p_Init)(const char *appid, ndl_release_cb cb);
static int (*p_Quit)(void);
static const char *(*p_GetError)(void);
static int (*p_Load)(ndl_info_t *info, ndl_load_cb cb);
static int (*p_Unload)(void);
static int (*p_Play)(void *buf, unsigned int size, long long pts);
static int (*p_SetArea)(int x, int y, int w, int h);
static int (*p_GetRenderBufferLength)(int *len);
static int (*p_SetWindowId)(const char *id);

/* SDL (TV /usr/lib/libSDL2-2.0.so.0, the one NDL's impl links) */
static int (*sdl_Init)(uint32_t);
static const char *(*sdl_GetError)(void);
static const char *(*sdl_GetCurrentVideoDriver)(void);
static void *(*sdl_CreateWindow)(const char *, int, int, int, int, uint32_t);
static void *(*sdl_CreateRenderer)(void *, int, uint32_t);
static int (*sdl_SetRenderDrawColor)(void *, uint8_t, uint8_t, uint8_t, uint8_t);
static int (*sdl_SetRenderDrawBlendMode)(void *, int);
static int (*sdl_RenderClear)(void *);
static void (*sdl_RenderPresent)(void *);
static int (*sdl_PollEvent)(void *);
static int sdl_on;

static volatile sig_atomic_t quit;
static int sf_mode; /* the current stream goes to Starfish (sf.c), ahead mode */
static int ndl_inited, loaded;
static ndl_info_t info;
static struct timespec load_time;
static unsigned long nfeed, nfail;

void avd_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void avd_log(const char *fmt, ...)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	fprintf(stderr, "[%ld.%03ld] atlvdec: ", (long)ts.tv_sec, ts.tv_nsec / 1000000);
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
}
#define LOG(...) avd_log(__VA_ARGS__)

static const char *err(void)
{
	const char *e = p_GetError ? p_GetError() : NULL;
	return e ? e : "?";
}

static void sdl_pump(void)
{
	uint8_t ev[64];
	if (sdl_on && sdl_PollEvent)
		while (sdl_PollEvent(ev)) {
		}
}

static void sdl_setup(void)
{
	const char *m = getenv("ATLVDEC_SDL");
#ifdef NDL_STUB
	int mode = m && *m ? atoi(m) : 0;
#else
	int mode = m && *m ? atoi(m) : 2;
#endif
	if (!mode)
		return;
	void *h = dlopen("libSDL2-2.0.so.0", RTLD_NOW | RTLD_GLOBAL);
	if (!h) {
		LOG("SDL: dlopen: %s", dlerror());
		return;
	}
	*(void **)&sdl_Init = dlsym(h, "SDL_Init");
	*(void **)&sdl_GetError = dlsym(h, "SDL_GetError");
	*(void **)&sdl_GetCurrentVideoDriver = dlsym(h, "SDL_GetCurrentVideoDriver");
	*(void **)&sdl_CreateWindow = dlsym(h, "SDL_CreateWindow");
	*(void **)&sdl_CreateRenderer = dlsym(h, "SDL_CreateRenderer");
	*(void **)&sdl_SetRenderDrawColor = dlsym(h, "SDL_SetRenderDrawColor");
	*(void **)&sdl_SetRenderDrawBlendMode = dlsym(h, "SDL_SetRenderDrawBlendMode");
	*(void **)&sdl_RenderClear = dlsym(h, "SDL_RenderClear");
	*(void **)&sdl_RenderPresent = dlsym(h, "SDL_RenderPresent");
	*(void **)&sdl_PollEvent = dlsym(h, "SDL_PollEvent");
	if (!sdl_Init || sdl_Init(0x20 /* SDL_INIT_VIDEO */)) {
		LOG("SDL_Init(VIDEO) failed: %s", sdl_GetError ? sdl_GetError() : "?");
		return;
	}
	sdl_on = 1;
	LOG("SDL video up (driver %s)", sdl_GetCurrentVideoDriver ? sdl_GetCurrentVideoDriver() : "?");
	if (mode >= 2 && sdl_CreateWindow) {
		void *w = sdl_CreateWindow("atlvdec", 0x1FFF0000, 0x1FFF0000, 1920, 1080, 0x1 | 0x4 /* FULLSCREEN|SHOWN */);
		void *r = w && sdl_CreateRenderer ? sdl_CreateRenderer(w, -1, 0) : NULL;
		LOG("SDL window %p renderer %p %s", w, r, w ? "" : sdl_GetError());
		if (r) {
			sdl_SetRenderDrawBlendMode(r, 0);
			sdl_SetRenderDrawColor(r, 0, 0, 0, 0);
			sdl_RenderClear(r);
			sdl_RenderPresent(r);
		}
		for (int i = 0; i < 50; i++) {
			sdl_pump();
			usleep(10000);
		}
	}
}

static int sdl_done;

/* NDL's impl calls SDL_webOSCreateExportedWindow()/SDL_webOSSetExportedWindow() (moonlight-tv: on the app's own SDL
 * window). atlvdec exports these symbols (-rdynamic), so NDL binds to them: they log, forward to the TV's libSDL2 and
 * write the video element's window id to ATLVDEC_VIDEO_WINID_FILE; xdgshim (XDGSHIM_IMPORT) imports it into the ATL
 * window with a punch-through. */
static void *sdl_handle(void)
{
	static void *h;
	if (!h)
		h = dlopen("libSDL2-2.0.so.0", RTLD_NOW | RTLD_GLOBAL);
	return h;
}
static void *sdl_sym(const char *s) /* never dlsym(NULL): that finds our own interposer */
{
	void *h = sdl_handle();
	return h ? dlsym(h, s) : NULL;
}
static void publish_winid(const char *id)
{
	const char *f = getenv("ATLVDEC_VIDEO_WINID_FILE");
	if (!f || !*f || !id)
		return;
	char tmp[256];
	snprintf(tmp, sizeof(tmp), "%s.tmp", f);
	FILE *fp = fopen(tmp, "w");
	if (fp) {
		fputs(id, fp);
		fclose(fp);
		chmod(tmp, 0666);
		rename(tmp, f);
	}
}
/* ATL-window binding (default when ATLVDEC_WINID_FILE is set, i.e. run.sh VIDEO_EXPORT=1; ATLVDEC_OWNWIN=1 turns it
 * off): xdgshim exported the visible ATL toplevel as a webOS video element and wrote its id to ATLVDEC_WINID_FILE.
 * NDL's SDL_webOSCreateExportedWindow() gets that id instead of a new element on the helper's own (never shown) SDL
 * window, so the media pipeline puts the video under the ATL window - the moonlight-tv model with the window owned by
 * xdgshim. NDL's SDL_webOSSetExportedWindow(src, dst) for it goes to xdgshim through ATLVDEC_REGION_FILE
 * (default <winid file>.region, "sx sy sw sh dx dy dw dh"), which xdgshim applies with set_exported_window. */
static char atl_wid[128];
static const char *atlwin_file(void)
{
	const char *f = getenv("ATLVDEC_WINID_FILE"), *o = getenv("ATLVDEC_OWNWIN");
	return f && *f && !(o && !strcmp(o, "1")) ? f : NULL;
}
static const char *atlwin_id(int wait_ms)
{
	const char *f = atlwin_file();
	if (!f)
		return NULL;
	for (int t = 0; !atl_wid[0] && t <= wait_ms; t += 100) {
		FILE *fp = fopen(f, "r");
		if (fp) {
			if (!fgets(atl_wid, sizeof(atl_wid), fp))
				atl_wid[0] = 0;
			fclose(fp);
			atl_wid[strcspn(atl_wid, "\r\n")] = 0;
		}
		if (!atl_wid[0])
			usleep(100000);
	}
	return atl_wid[0] ? atl_wid : NULL;
}
static int last_reg[8], last_reg_ok;
static void atlwin_region(const int *src, const int *dst)
{
	const char *f = getenv("ATLVDEC_REGION_FILE");
	char def[256], tmp[300];
	if (!f || !*f) {
		snprintf(def, sizeof(def), "%s.region", atlwin_file());
		f = def;
	}
	snprintf(tmp, sizeof(tmp), "%s.tmp", f);
	FILE *fp = fopen(tmp, "w");
	if (!fp)
		return;
	fprintf(fp, "%d %d %d %d %d %d %d %d\n", src[0], src[1], src[2], src[3], dst[0], dst[1], dst[2], dst[3]);
	fclose(fp);
	chmod(tmp, 0666);
	rename(tmp, f);
	memcpy(last_reg, src, sizeof(int) * 4);
	memcpy(last_reg + 4, dst, sizeof(int) * 4);
	last_reg_ok = 1;
}
/* stream over (CLOSE / disconnect): remove the region file, so xdgshim closes the video hole and mutes the element;
 * a reused pipeline (next OPEN) writes the last region again */
static void atlwin_region_off(void)
{
	if (!atlwin_file())
		return;
	const char *f = getenv("ATLVDEC_REGION_FILE");
	char def[256];
	if (!f || !*f) {
		snprintf(def, sizeof(def), "%s.region", atlwin_file());
		f = def;
	}
	if (unlink(f) == 0)
		LOG("video region removed (hole closes)");
}
void avd_region_off(void) /* sf.c: the video is hidden */
{
	atlwin_region_off();
	memset(last_reg, 0, sizeof(last_reg));
	last_reg_ok = 0;
}
static void atlwin_region_again(void)
{
	if (last_reg_ok)
		atlwin_region(last_reg, last_reg + 4);
}
__attribute__((visibility("default"))) const char *SDL_webOSCreateExportedWindow(int type)
{
	const char *id = atlwin_id(5000);
	if (id) {
		LOG("SDL_webOSCreateExportedWindow(%d) = %s (the ATL window, exported by xdgshim)", type, id);
		return id;
	}
	if (atlwin_file())
		LOG("no ATL window id in %s, using the helper's SDL window", atlwin_file());
	const char *(*real)(int) = sdl_sym("SDL_webOSCreateExportedWindow");
	id = real ? real(type) : NULL;
	LOG("SDL_webOSCreateExportedWindow(%d) = %s", type, id ? id : "(null)");
	publish_winid(id);
	return id;
}
__attribute__((visibility("default"))) void *SDL_webOSSetExportedWindow(const char *id, const int *src, const int *dst)
{
	if (id && atl_wid[0] && !strcmp(id, atl_wid)) {
		static const int full[4] = {0, 0, 1920, 1080};
		atlwin_region(src ? src : full, dst ? dst : full);
		LOG("SDL_webOSSetExportedWindow(%s, src %d,%d %dx%d, dst %d,%d %dx%d) -> xdgshim", id, src ? src[0] : 0, src ? src[1] : 0,
		    src ? src[2] : 1920, src ? src[3] : 1080, dst ? dst[0] : 0, dst ? dst[1] : 0, dst ? dst[2] : 1920, dst ? dst[3] : 1080);
		return (void *)1; /* SDL_TRUE */
	}
	void *(*real)(const char *, const int *, const int *) = sdl_sym("SDL_webOSSetExportedWindow");
	void *r = real ? real(id, src, dst) : NULL;
	LOG("SDL_webOSSetExportedWindow(%s, src %d,%d %dx%d, dst %d,%d %dx%d) = %p", id ? id : "-", src ? src[0] : -1, src ? src[1] : -1,
	    src ? src[2] : -1, src ? src[3] : -1, dst ? dst[0] : -1, dst ? dst[1] : -1, dst ? dst[2] : -1, dst ? dst[3] : -1, r);
	return r;
}
__attribute__((visibility("default"))) void SDL_webOSDestroyExportedWindow(const char *id)
{
	if (id && atl_wid[0] && !strcmp(id, atl_wid)) {
		LOG("SDL_webOSDestroyExportedWindow(%s): the ATL window, kept", id);
		return;
	}
	void (*real)(const char *) = sdl_sym("SDL_webOSDestroyExportedWindow");
	LOG("SDL_webOSDestroyExportedWindow(%s)", id ? id : "-");
	if (real)
		real(id);
}

static int ndl_resolve(char *msg, size_t n)
{
	void *h;
	if (!sdl_done++)
		sdl_setup();
#ifdef NDL_STUB
	h = dlopen(NULL, RTLD_NOW);
#else
	const char *lib = getenv("ATL_NDL_LIB");
	h = dlopen(lib && *lib ? lib : "libNDL_directmedia.so.1", RTLD_NOW | RTLD_GLOBAL);
#endif
	if (!h) {
		snprintf(msg, n, "dlopen: %s", dlerror());
		return -1;
	}
#define R(p, s)                                                \
	if (!(*(void **)&p = dlsym(h, s))) {                       \
		snprintf(msg, n, "missing %s", s);                     \
		return -1;                                             \
	}
	R(p_Init, "NDL_DirectMediaInit");
	R(p_Quit, "NDL_DirectMediaQuit");
	R(p_Load, "NDL_DirectMediaLoad");
	R(p_Unload, "NDL_DirectMediaUnload");
	R(p_Play, "NDL_DirectVideoPlay");
#undef R
	*(void **)&p_GetError = dlsym(h, "NDL_DirectMediaGetError");
	*(void **)&p_SetArea = dlsym(h, "NDL_DirectVideoSetArea");
	*(void **)&p_GetRenderBufferLength = dlsym(h, "NDL_DirectVideoGetRenderBufferLength");
	*(void **)&p_SetWindowId = dlsym(h, "NDL_DirectMediaSetWindowId");
	return 0;
}

static void release_cb(const char *type)
{
	LOG("NDL resource released: %s", type ? type : "?");
	loaded = 0;
}

static void load_cb(int type, long long num, const char *str)
{
	const char *n = type == 0x16 ? "LOADCOMPLETED" : type == 0x17 ? "UNLOADCOMPLETED" : type == 0x1a ? "PLAYING" : "";
	LOG("NDL callback type=%d %s num=%lld str=%.200s", type, n, num, str ? str : "");
}

/* Video area. On the TV only some SetArea calls take effect (observed: the plane stayed at the mini-player
 * rect after a later fullscreen SetArea), so the latest area is re-applied 0.3 s, 1 s and 3 s after each change
 * and after every load; fullscreen is sent as a nudge (1,1,1918,1078) then (0,0,1920,1080) - only with
 * ATLVDEC_AREA_MODE=reapply (that made the picture disappear on the TV). Default "live": one SetArea per change and
 * one after every load. ATLVDEC_AREA=full ignores ATL's rects and always uses fullscreen. */
static struct avd_area area = {0, 0, 1920, 1080};
static int area_set, area_step;
static struct timespec area_t0;
static double since(const struct timespec *t)
{
	struct timespec n;
	clock_gettime(CLOCK_MONOTONIC, &n);
	return (n.tv_sec - t->tv_sec) + (n.tv_nsec - t->tv_nsec) / 1e9;
}
static void area_apply(const char *why)
{
	if (!p_SetArea || !loaded)
		return;
	struct avd_area r = area;
	const char *f = getenv("ATLVDEC_AREA");
	if (f && !strcmp(f, "full"))
		r = (struct avd_area){0, 0, 1920, 1080};
	const char *fr = getenv("ATLVDEC_FULL_RECT");
	struct avd_area s;
	if (r.x == 0 && r.y == 0 && r.w == 1920 && r.h == 1080 && fr && sscanf(fr, "%d %d %d %d", &s.x, &s.y, &s.w, &s.h) == 4 && s.w > 0 && s.h > 0)
		r = s;
	const char *mode = getenv("ATLVDEC_AREA_MODE");
	int nudge = mode && !strcmp(mode, "reapply");
	int full = nudge && r.x == 0 && r.y == 0 && r.w == 1920 && r.h == 1080, rc0 = 0;
	if (full)
		rc0 = p_SetArea(1, 1, 1918, 1078);
	int rc = p_SetArea(r.x, r.y, r.w, r.h);
	LOG("NDL_DirectVideoSetArea(%d, %d, %d, %d) = %d%s (%s)", r.x, r.y, r.w, r.h, rc, full ? (rc0 ? " nudge failed" : " +nudge") : "", why);
}
static void area_changed(void)
{
	const char *mode = getenv("ATLVDEC_AREA_MODE");
	area_set = 1;
	area_step = mode && !strcmp(mode, "reapply") ? 0 : 3; /* default "live": one SetArea per change, no re-apply */
	clock_gettime(CLOCK_MONOTONIC, &area_t0);
	area_apply("new");
}
/* ATLVDEC_AREA_FILE=<f>: "x y w h" written by a test script; applied when it changes (polled every 0.5 s) */
static void area_file_tick(void)
{
	static struct timespec last;
	static char prev[64];
	const char *f = getenv("ATLVDEC_AREA_FILE");
	if (!f || !*f || !loaded || since(&last) < 0.5)
		return;
	clock_gettime(CLOCK_MONOTONIC, &last);
	char b[64] = "";
	FILE *fp = fopen(f, "r");
	if (!fp)
		return;
	if (!fgets(b, sizeof(b), fp))
		b[0] = 0;
	fclose(fp);
	struct avd_area r;
	if (!strcmp(b, prev) || sscanf(b, "%d %d %d %d", &r.x, &r.y, &r.w, &r.h) != 4)
		return;
	strcpy(prev, b);
	int rc = p_SetArea ? p_SetArea(r.x, r.y, r.w, r.h) : -1;
	LOG("NDL_DirectVideoSetArea(%d, %d, %d, %d) = %d (area file)", r.x, r.y, r.w, r.h, rc);
}

static void area_tick(void)
{
	static const double at[] = {0.3, 1.0, 3.0};
	if (!area_set || area_step >= 3 || since(&area_t0) < at[area_step])
		return;
	area_step++;
	area_apply("reapply");
}

static int load(void)
{
	const char *wid = getenv("ATLVDEC_WINID");
	const char *wf = getenv("ATLVDEC_WINID_FILE"); /* written by xdgshim XDGSHIM_EXPORT (app window exported as video) */
	char wbuf[128] = "";
	if ((!wid || !*wid) && wf && *wf) {
		for (int i = 0; i < 30 && !wbuf[0]; i++) {
			FILE *f = fopen(wf, "r");
			if (f) {
				if (!fgets(wbuf, sizeof(wbuf), f))
					wbuf[0] = 0;
				fclose(f);
			}
			if (!wbuf[0])
				usleep(100000);
		}
		wbuf[strcspn(wbuf, "\r\n")] = 0;
		if (!wbuf[0])
			LOG("no exported window id in %s", wf);
		wid = wbuf;
	}
	if (wid && *wid && p_SetWindowId)
		LOG("NDL_DirectMediaSetWindowId(%s) = %d", wid, p_SetWindowId(wid));
	int rc = p_Load(&info, load_cb);
	LOG("NDL_DirectMediaLoad(video type=%d %dx%d, no audio) = %d%s%s", info.video.type, info.video.width,
	    info.video.height, rc, rc ? " " : "", rc ? err() : "");
	if (rc == 0) {
		loaded = 1;
		clock_gettime(CLOCK_MONOTONIC, &load_time);
		if (area_set)
			area_changed();
	}
	return rc;
}

static int linger_on;
static struct timespec linger_t0;

/* NDL keeps the pinned pointers rebuilt by a TGVM program past p_Play(), for the whole loaded
 * stream; per-run temporary allocations are already released by tg_vm_exec. */
static struct tg_vm vm;
static int vm_inited;

static void vm_cleanup(void)
{
	if (!vm_inited)
		return;
	tg_vm_destroy(&vm);
	memset(&vm, 0, sizeof(vm));
	vm_inited = 0;
}

static void unload(void)
{
	linger_on = 0;
	if (!loaded) {
		vm_cleanup();
		return;
	}
	loaded = 0;
	int rc = p_Unload();
	vm_cleanup();
	LOG("NDL_DirectMediaUnload() = %d (fed %lu, failed %lu)", rc, nfeed, nfail);
}

/* Stream ended (CLOSE / disconnect / replaced). ExoPlayer re-creates the codec when the app swaps or detaches its
 * Surface (SDK < 23 path) and waits only 2 s ("Detaching surface timed out"), but an NDL load takes ~2 s: so the
 * decoder stays loaded for ATLVDEC_LINGER seconds (default 3, 0 = unload at once) and an OPEN with the same codec
 * and size in that time reuses it (replies at once; the new codec's first AU carries csd, the decoder continues).
 * Starfish takes another size too, a quality switch (sf.c, resize). */
static double linger_s(void)
{
	const char *l = getenv("ATLVDEC_LINGER");
	return l && *l ? atof(l) : 3.0;
}
static void unload_later(const char *why)
{
	if (sf_mode) {
		sf_hold(); /* the picture holds; a reuse continues the timeline */
		/* still waiting for its audio track: nothing to keep, and the Load would run for a closed video */
		if (linger_s() <= 0 || !sf_is_loaded()) {
			sf_unload();
			sf_mode = 0;
			return;
		}
		if (!linger_on) {
			linger_on = 1;
			clock_gettime(CLOCK_MONOTONIC, &linger_t0);
			LOG("%s: Starfish stays loaded for %.1f s", why, linger_s());
		}
		return;
	}
	if (!loaded || linger_s() <= 0) {
		unload();
		memset(&info, 0, sizeof(info));
		return;
	}
	if (linger_on)
		return; /* CLOSE, then the disconnect */
	linger_on = 1;
	clock_gettime(CLOCK_MONOTONIC, &linger_t0);
	LOG("%s: decoder stays loaded for %.1f s", why, linger_s());
}
static void linger_tick(void)
{
	if (linger_on && since(&linger_t0) >= linger_s()) {
		LOG("linger over");
		if (sf_mode) {
			linger_on = 0;
			sf_unload();
			sf_mode = 0;
			return;
		}
		unload();
		memset(&info, 0, sizeof(info));
	}
}

static long long ms_since_load(void)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (now.tv_sec - load_time.tv_sec) * 1000LL + (now.tv_nsec - load_time.tv_nsec) / 1000000;
}

static int read_full(int fd, void *buf, size_t n)
{
	char *p = buf;
	while (n) {
		ssize_t r = read(fd, p, n);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return -1;
		p += r;
		n -= r;
	}
	return 0;
}

static int write_full(int fd, const void *buf, size_t n)
{
	const char *p = buf;
	while (n) {
		ssize_t r = send(fd, p, n, MSG_NOSIGNAL);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return -1;
		p += r;
		n -= r;
	}
	return 0;
}

static int answered; /* a fresh process in mid-stream (sq_write): the client got its reply from the one before */
static void reply(int fd, int status, const char *msg)
{
	if (answered && !status)
		return;
	struct {
		struct avd_hdr h;
		struct avd_result r;
	} m;
	memset(&m, 0, sizeof(m));
	m.h.type = AVD_RESULT;
	m.h.len = sizeof(m.r);
	m.r.status = status;
	snprintf(m.r.msg, sizeof(m.r.msg), "%s", msg);
	write_full(fd, &m, sizeof(m));
}

static const char *backend_env(void)
{
	const char *b = getenv("ATLVDEC_BACKEND");
	return b && *b ? b : "auto";
}

/* VIDEO_EXPORT=0 with ATLVDEC_VIDEO_WINID_FILE: Starfish on this process's own LG-SDL video element, which xdgshim
 * imports into the ATL window with a punch-through (the CloudStream/wnk model; it shows the picture on webOS 10) */
static int own_video_win(void)
{
	const char *f = getenv("ATLVDEC_VIDEO_WINID_FILE");
	return f && *f;
}

/* webOS 3 and 4: the compositor exports no window, ACB places the picture. On webOS 3 as long as LG's player works
 * there (caps.h); ATLVDEC_LEGACY_ACB=0 leaves it out, 1 uses it whatever happened before. */
static int legacy_plane(void)
{
	const char *opt = getenv("ATLVDEC_LEGACY_ACB");
	if (caps.webos != 3)
		return caps.webos == 4;
	return opt && *opt ? !strcmp(opt, "1") : caps_player_ok();
}
/* Capability reporting and OPEN must agree on how to display the picture. */
static int starfish_ready(char *why, size_t n)
{
	if (!caps.jail_ok)
		return snprintf(why, n, "this TV's jail lacks /dev/rtkmem (Homebrew Channel 0.8+ repairs it)"), 0;
	if (!strcmp(backend_env(), "ndl"))
		return snprintf(why, n, "ATLVDEC_BACKEND=ndl"), 0;
	if (caps.webos == 3 && !legacy_plane()) /* no window will come: say so at once */
		return snprintf(why, n, "LG's player is off on this TV"), 0;
	if (!legacy_plane() && !atlwin_file() && !own_video_win())
		return snprintf(why, n, "no exported ATL window (VIDEO_EXPORT off)"), 0;
	return !sf_available(legacy_plane(), why, n);
}

static int want_starfish(const struct avd_open *o, char *why, size_t n)
{
	if (!(o->flags & AVD_OPEN_AHEAD))
		return snprintf(why, n, "client feeds at release time (protocol 1)"), 0;
	if (!starfish_ready(why, n))
		return 0;
	if (!sf_codec_ok(o->codec))
		return snprintf(why, n, "codec %u not reported by this TV's decoder", o->codec), 0;
	return 1;
}

/* fresh process for the next Starfish pipeline (see sf_need_fresh): exec ourselves with the listening socket, this
 * client and its OPEN, so ATL sees no gap (the client stays connected, the reply comes from the new process) */
static int g_ls = -1, g_als = -1;
static char **g_argv;
static void sq_drop(void);
static int sq_write(FILE *f);
static const char *pending_path(void)
{
	static char p[96];
	snprintf(p, sizeof(p), "/tmp/atlvdec-open-%d", (int)getpid());
	return p;
}
static void fresh_exec(int cl, const struct avd_open *o)
{
	const char *pp = pending_path();
	FILE *f = fopen(pp, "wb");
	if (!f || fwrite(o, sizeof(*o), 1, f) != 1 || (sf_resize_failed() && sq_write(f))) {
		LOG("fresh process: cannot write %s: %s", pp, strerror(errno));
		if (f)
			fclose(f);
		return;
	}
	fclose(f);
	char b[32];
	snprintf(b, sizeof(b), "%d", g_ls), setenv("ATLVDEC_LISTEN_FD", b, 1);
	snprintf(b, sizeof(b), "%d", cl), setenv("ATLVDEC_CLIENT_FD", b, 1);
	setenv("ATLVDEC_PENDING_OPEN", pp, 1);
	if (g_als >= 0) /* Mode B's audio socket; its track (bound to this pipeline) is dropped and goes back to ALSA */
		snprintf(b, sizeof(b), "%d", g_als), setenv("ATLVDEC_ALISTEN_FD", b, 1);
	for (int fd = g_ls, i = 0; i < 3; fd = i == 0 ? cl : g_als, i++) {
		int fl = fd >= 0 ? fcntl(fd, F_GETFD) : -1;
		if (fl >= 0)
			fcntl(fd, F_SETFD, fl & ~FD_CLOEXEC);
	}
	LOG("fresh process for the next Starfish pipeline (re-exec)");
	sq_drop();
	sf_unload();
	unload();
	execv("/proc/self/exe", g_argv);
	LOG("re-exec failed: %s (staying in this process)", strerror(errno));
	unsetenv("ATLVDEC_LISTEN_FD"), unsetenv("ATLVDEC_CLIENT_FD"), unsetenv("ATLVDEC_PENDING_OPEN"), unsetenv("ATLVDEC_ALISTEN_FD");
	if (g_als >= 0)
		fcntl(g_als, F_SETFD, FD_CLOEXEC);
	unlink(pp);
}

static struct avd_open last_open;
static int ndl_ahead; /* the client feeds ahead, but its Starfish Load failed after the reply: see sf_check() */
static int ndl_open(const struct avd_open *o, char *msg, size_t n);

static void do_open(int fd, const struct avd_open *o)
{
	last_open = *o;
	ndl_ahead = 0;
	char msg[160] = "";
	char why[160] = "";
	if (want_starfish(o, why, sizeof(why))) {
		if (sf_same_stream(o)) {
			linger_on = 0;
			sf_mode = 1;
			sf_reuse(o);
			atlwin_region_again();
			reply(fd, 0, sf_is_mode_b() ? "ok starfish ahead audio (reused)" : "ok starfish ahead (reused)");
			return;
		}
		unload(); /* an NDL stream that lingers */
		if (sf_need_fresh())
			fresh_exec(fd, o); /* returns only if the re-exec failed */
		int acb = legacy_plane();
		const char *id = acb ? NULL : atlwin_id(5000);
		if (!acb && !id && !atlwin_file()) {
			/* No ATL window binding (run.sh VIDEO_EXPORT=0): the CloudStream/wnk model, Starfish on a video element
			 * this process exports with LG's SDL (SDL_webOSCreateExportedWindow(0)), placed full screen; its id goes
			 * to ATLVDEC_VIDEO_WINID_FILE for xdgshim's XDGSHIM_IMPORT punch-through. */
			static char own[128];
			if (!own[0]) {
				if (!sdl_done++)
					sdl_setup();
				const char *w = SDL_webOSCreateExportedWindow(0);
				if (w && *w) {
					snprintf(own, sizeof(own), "%s", w);
					static const int full[4] = {0, 0, 1920, 1080};
					SDL_webOSSetExportedWindow(own, full, full);
				}
			}
			if (own[0])
				id = own;
		}
		if ((acb || id) && !sf_open(o, id, msg, sizeof(msg))) {
			linger_on = 0;
			sf_mode = 1;
			LOG("OPEN -> Starfish (%s)", msg);
			reply(fd, 0, msg);
			return;
		}
		if (!acb && !id)
			snprintf(msg, sizeof(msg), "no ATL window id");
		else if (o->dolby_profile == 8 && sf_need_fresh()) { /* its Load was refused: as the HDR10, HLG or SDR it also is */
			struct avd_open plain = *o;
			plain.dolby_profile = 0;
			fresh_exec(fd, &plain);
		}
		LOG("Starfish failed: %s%s", msg, caps.ndl_v2_ok && strcmp(backend_env(), "starfish") ? "; using NDL" : "");
		if (!strcmp(backend_env(), "starfish")) {
			reply(fd, -4, msg);
			return;
		}
	} else if (o->flags & AVD_OPEN_AHEAD) {
		LOG("NDL for this stream: %s", why);
	}
	sf_mode = 0;
	sf_unload();
	msg[0] = 0;
	int rc = ndl_open(o, msg, sizeof(msg));
	reply(fd, rc, msg);
}

/* the stream on NDL: 0, or the error for the client and why */
static int ndl_open(const struct avd_open *o, char *msg, size_t n)
{
	if (o->codec == AVD_CODEC_MPEG2 || o->codec == AVD_CODEC_VP8) { /* NDL has neither: ATL decodes it with FFmpeg */
		LOG("%s needs the Starfish pipeline; refused", o->codec == AVD_CODEC_VP8 ? "VP8" : "MPEG-2");
		snprintf(msg, n, "%s only on Starfish", o->codec == AVD_CODEC_VP8 ? "VP8" : "MPEG-2");
		return -5;
	}
	if (!caps.ndl_v2_ok) { /* atlvdec speaks NDL API v2 only; v1's same-named calls on webOS 4 kill the process */
		snprintf(msg, n, "%s", !caps.jail_ok ? "jail lacks /dev/rtkmem" : caps.ndl == 1 ? "NDL API v1 only (webOS 4)" :
		         caps.ndl == 2 ? "NDL v2 needs webOS 5+" : "no NDL");
		LOG("NDL refused: %s", msg);
		return -6;
	}
	if (!p_Play && ndl_resolve(msg, n)) {
		LOG("NDL unavailable: %s", msg);
		return -1;
	}
	if (!ndl_inited) {
		const char *appid = getenv("APPID");
		int rc = p_Init(appid ? appid : "", release_cb);
		LOG("NDL_DirectMediaInit(%s) = %d%s%s", appid ? appid : "", rc, rc ? " " : "", rc ? err() : "");
		if (rc) {
			snprintf(msg, n, "init %d %s", rc, err());
			return -2;
		}
		ndl_inited = 1;
	}
	int type = o->codec >= AVD_CODEC_H264 && o->codec <= AVD_CODEC_AV1 ? (int)o->codec : 1, w = o->width ? (int)o->width : 1920,
	    h = o->height ? (int)o->height : 1080;
	if (loaded && info.video.type == type && info.video.width == w && info.video.height == h) {
		linger_on = 0;
		LOG("OPEN reuses the loaded decoder (fed %lu)", nfeed);
		snprintf(msg, n, "ok (reused)");
		return 0;
	}
	unload();
	memset(&info, 0, sizeof(info));
	info.video.type = type;
	info.video.width = o->width ? (int)o->width : 1920;
	info.video.height = o->height ? (int)o->height : 1080;
	nfeed = nfail = 0;
	int rc = load();
	if (rc) {
		snprintf(msg, n, "load %d %s", rc, err());
		return -3;
	}
	snprintf(msg, n, "ok");
	return 0;
}

static long long mono_ns(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000000LL + t.tv_nsec;
}

/* pacing stats, logged every 300 feeds: gaps between feeds, how far ahead of its due time an AU arrived, late feeds */
static struct {
	long long last_ns, gap_max, gap_sum, early_max, early_sum;
	unsigned long n, gaps50, late, nodue;
} st;

static void pace_log(void);
static unsigned long sm_resets, sm_count;
static long long sm_err_sum;
static void smooth_reset(void);
static void do_feed(void *buf, uint32_t len, long long due_ns, long long recv_ns)
{
	if (!loaded) {
		/* resource was taken (e.g. by the TV) or a FLUSH reload failed: try to get it back */
		if (!info.video.type || load())
			return;
	}
	long long pts = ms_since_load(), now = mono_ns();
	uint8_t *fbuf = (uint8_t *) buf;
	uint32_t flen = len, plen = 0;
	int off = tg_vm_find(buf, len, &plen);
	if (off > 0) {
		p_Play(buf, (uint32_t) off, pts);
		fbuf += off;
	}
	if (off >= 0) {
		if (!vm_inited) {
			if (tg_vm_init(&vm)) return;
			vm_inited = 1;
		}
		if (tg_vm_unwrap(&vm, fbuf, plen, &fbuf, &flen) < 0)
			return;
	}
	int rc = p_Play(fbuf, flen, pts);
	len = flen;
	nfeed++;
	if (rc)
		nfail++;
	if (st.last_ns) {
		long long g = now - st.last_ns;
		st.gap_sum += g;
		if (g > st.gap_max)
			st.gap_max = g;
		if (g > 50000000)
			st.gaps50++;
	}
	st.last_ns = now;
	st.n++;
	if (!due_ns)
		st.nodue++;
	else {
		long long e = due_ns - recv_ns;
		st.early_sum += e;
		if (e > st.early_max)
			st.early_max = e;
		if (now - due_ns > 10000000)
			st.late++;
	}
	if (nfeed <= 5 || nfeed % 300 == 0 || (rc && nfail <= 10)) {
		int bl = -1;
		if (p_GetRenderBufferLength)
			p_GetRenderBufferLength(&bl);
		LOG("NDL_DirectVideoPlay(#%lu, %u bytes, pts %lld ms) = %d%s%s renderbuf=%d", nfeed, len, pts, rc,
		    rc ? " " : "", rc ? err() : "", bl);
	}
	if (st.n >= 300)
		pace_log();
}

/* NDL has no pause: its video plays while it is fed (Starfish tells the screen saver guard itself, sf.c) */
static void ndl_guard(void)
{
	if (!sf_mode)
		ssguard_state(loaded && st.last_ns && mono_ns() - st.last_ns < 5000000000LL);
}

static void pace_log(void)
{
	if (st.n) {
		unsigned long d = st.n - st.nodue;
		LOG("pacing: %lu feeds, gap avg %.1f max %.1f ms, %lu gaps > 50 ms; due-time early avg %.1f max %.1f ms, %lu late > 10 ms, %lu without due",
		    st.n, st.gap_sum / 1e6 / (st.n > 1 ? st.n - 1 : 1), st.gap_max / 1e6, st.gaps50, d ? st.early_sum / 1e6 / d : 0.0,
		    st.early_max / 1e6, st.late, st.nodue);
		if (sm_count)
			LOG("smoothing: %lu dues, ExoPlayer jitter avg %.1f ms, %lu grid restarts", sm_count, sm_err_sum / 1e6 / sm_count, sm_resets);
		sm_count = sm_resets = 0;
		sm_err_sum = 0;
	}
	long long keep = st.last_ns;
	memset(&st, 0, sizeof(st));
	st.last_ns = keep;
}

/* AUs waiting for their due time (AVD_DUE before the FEEDs of one MediaCodec.releaseOutputBuffer) */
struct pend {
	void *buf;
	uint32_t len;
	long long due, recv;
};
static struct pend *pq;
static int pq_n, pq_cap;
static long long next_due;

/* ATLVDEC_SMOOTH (default 1; 0 = feed at ExoPlayer's due times as given). ExoPlayer snaps each frame's release time
 * to ATL's 60 Hz Choreographer grid, which is not phase-locked to the panel, and derives it from ATL's audio clock,
 * which jitters: due times wander several ms around the frame grid, and in low-delay mode NDL shows a frame on the
 * first refresh after it is decoded, so frames land on random refreshes (uneven, "gappy" motion even at 0 drops).
 * Smoothing feeds on a steady grid instead: frame period = mean of recent due deltas; each due is mapped to the next
 * slot(s) of the grid and the grid's phase follows ExoPlayer slowly (1/16 of the error per frame), which keeps A/V
 * sync. A jump (seek, pause, speed change, > 3 slots or backwards) restarts the grid at the given due. */
static long long sm_hist[16], sm_raw, sm_sched;
static int sm_n, sm_i;

static int smooth_on(void)
{
	const char *s = getenv("ATLVDEC_SMOOTH");
	return !(s && !strcmp(s, "0"));
}

/* ATLVDEC_SMOOTH_DELAY_MS (default 20): show frames this much after ExoPlayer's due time, so a frame released only
 * just before its due time is still waiting when its grid slot comes (ExoPlayer releases 15-50 ms early); below
 * lip-sync perception (TVs already add ~20-40 ms of their own) */
static long long smooth_delay_ns(void)
{
	const char *s = getenv("ATLVDEC_SMOOTH_DELAY_MS");
	return (s && *s ? atoll(s) : 20) * 1000000LL;
}

static void smooth_reset(void)
{
	sm_raw = sm_sched = 0;
	sm_n = sm_i = 0;
}

static long long smooth_due(long long d)
{
	if (!smooth_on() || !d)
		return d;
	if (sm_raw && d > sm_raw && d - sm_raw < 200000000LL) {
		sm_hist[sm_i] = d - sm_raw;
		sm_i = (sm_i + 1) % 16;
		if (sm_n < 16)
			sm_n++;
	}
	sm_raw = d;
	if (sm_n < 8 || !sm_sched) {
		sm_sched = d;
		return d + smooth_delay_ns();
	}
	long long p = 0;
	for (int i = 0; i < sm_n; i++)
		p += sm_hist[i];
	p /= sm_n;
	if (p <= 0) {
		sm_sched = d;
		return d;
	}
	long long k = (d - sm_sched + p / 2) / p; /* grid slots since the last scheduled frame */
	if (d < sm_sched || k > 3) {
		sm_resets++;
		smooth_reset();
		sm_raw = d;
		return d;
	}
	if (k < 1)
		k = 1;
	long long pred = sm_sched + k * p, err = d - pred;
	sm_sched = pred + err / 16;
	sm_count++;
	sm_err_sum += err < 0 ? -err : err;
	return sm_sched + smooth_delay_ns();
}

static int pace_on(void)
{
	const char *p = getenv("ATLVDEC_PACE");
	return !(p && !strcmp(p, "0"));
}
static long long lead_ns(void)
{
	const char *l = getenv("ATLVDEC_LEAD_MS");
	return (l && *l ? atoll(l) : 15) * 1000000LL;
}
static void pq_drop(void)
{
	for (int i = 0; i < pq_n; i++)
		free(pq[i].buf);
	pq_n = 0;
}
/* feed what is due; returns ms until the next AU is due (-1: none waiting) */
static int pq_run(void)
{
	int i = 0;
	long long now = mono_ns();
	while (i < pq_n && pq[i].due - lead_ns() <= now) {
		do_feed(pq[i].buf, pq[i].len, pq[i].due, pq[i].recv);
		free(pq[i].buf);
		i++;
		now = mono_ns();
	}
	if (i) {
		pq_n -= i;
		memmove(pq, pq + i, pq_n * sizeof(*pq));
	}
	if (!pq_n)
		return -1;
	long long w = pq[0].due - lead_ns() - now;
	return w <= 0 ? 0 : (int)(w / 1000000) + 1;
}
static void feed_msg(void *buf, uint32_t len)
{
	long long now = mono_ns(), due = next_due;
	if (due && due - now > 200000000LL)
		due = now + 200000000LL; /* ExoPlayer releases <= 50 ms early; never hold an AU longer than 0.2 s */
	if (!pace_on() || ((!due || due - lead_ns() <= now) && !pq_n)) {
		do_feed(buf, len, due, now);
		return;
	}
	if (pq_n && due < pq[pq_n - 1].due)
		due = pq[pq_n - 1].due; /* keep decode order */
	if (pq_n == pq_cap) {
		int ncap = pq_cap ? pq_cap * 2 : 16;
		struct pend *n = realloc(pq, ncap * sizeof(*pq));
		if (!n) {
			LOG("out of memory: AU fed now instead of paced");
			do_feed(buf, len, due, now);
			return;
		}
		pq = n;
		pq_cap = ncap;
	}
	void *c = malloc(len ? len : 1);
	if (!c) {
		LOG("out of memory: AU fed now instead of paced");
		do_feed(buf, len, due, now);
		return;
	}
	memcpy(c, buf, len);
	pq[pq_n++] = (struct pend){c, len, due, now};
	pq_run();
}

/* AUs Starfish refused with BufferFull, in decode order; retried from the main loop */
static struct pend *sq;
static int sq_n, sq_cap;
static unsigned long sq_drops;
static void sq_drop(void)
{
	for (int i = 0; i < sq_n; i++)
		free(sq[i].buf);
	sq_n = 0;
}
static void sf_feed_msg(void *buf, uint32_t len, int64_t pts);

/* fresh_exec in mid-stream: the video's area and the AUs the client sent already, those the pipeline had first */
static int sq_write(FILE *f)
{
	int a[4] = {0};
	if (!sf_area_now(a))
		memset(a, 0, sizeof(a));
	struct avd_hdr h = {AVD_AREA, sizeof(a), 0};
	int bad = fwrite(&h, sizeof(h), 1, f) != 1 || fwrite(a, sizeof(a), 1, f) != 1;
	const void *b;
	h.type = AVD_FEED;
	for (int i = 0; !bad && sf_kept(i, &b, &h.len, &h.pts_us); i++)
		bad = fwrite(&h, sizeof(h), 1, f) != 1 || fwrite(b, 1, h.len, f) != h.len;
	for (int i = 0; !bad && i < sq_n; i++) {
		h.len = sq[i].len, h.pts_us = sq[i].due;
		bad = fwrite(&h, sizeof(h), 1, f) != 1 || fwrite(sq[i].buf, 1, h.len, f) != h.len;
	}
	return bad;
}

/* the fresh process reads them once its pipeline is open */
static void sq_read(FILE *f)
{
	struct avd_hdr h;
	int n = 0;
	sf_behind();
	while (sf_mode && fread(&h, sizeof(h), 1, f) == 1 && h.len <= AVD_MAX_PAYLOAD) {
		char *b = calloc(1, h.len + 64);
		if (!b || fread(b, 1, h.len, f) != h.len) {
			free(b);
			break;
		}
		if (h.type == AVD_AREA && h.len == 4 * sizeof(int)) {
			int a[4];
			memcpy(a, b, sizeof(a));
			sf_area(a[0], a[1], a[2], a[3]);
		} else if (h.type == AVD_FEED) {
			sf_feed_msg(b, h.len, h.pts_us);
			n++;
		}
		free(b);
	}
	if (n)
		LOG("%d AUs handed over", n);
}

static void sq_run(void)
{
	int i = 0;
	while (i < sq_n) {
		int rc = sf_feed(sq[i].buf, sq[i].len, sq[i].due /* pts */);
		if (rc == 1)
			break;
		free(sq[i].buf);
		i++;
	}
	if (i) {
		sq_n -= i;
		memmove(sq, sq + i, sq_n * sizeof(*sq));
	}
}
static void sf_feed_msg(void *buf, uint32_t len, int64_t pts)
{
	if (!ndl_ahead && !sq_n && sf_feed(buf, len, pts) != 1)
		return;
	if (sq_n >= 600) { /* ~8 MB in the pipeline plus this: the decoder stopped taking data */
		if (sq_drops++ % 100 == 0)
			LOG("Starfish takes no data: dropping AUs (%lu)", sq_drops);
		return;
	}
	if (sq_n == sq_cap) {
		int ncap = sq_cap ? sq_cap * 2 : 32;
		struct pend *n = realloc(sq, ncap * sizeof(*sq));
		if (!n) {
			LOG("out of memory: AU dropped");
			return;
		}
		sq = n;
		sq_cap = ncap;
	}
	void *c = malloc(len ? len : 1);
	if (!c) {
		LOG("out of memory: AU dropped");
		return;
	}
	memcpy(c, buf, len);
	sq[sq_n++] = (struct pend){c, len, pts, 0};
}

/* The Load of a video that waited for its audio track runs after the client got its "ok ... ahead", as does the trial of
 * the first video on webOS 3, so its failure cannot be answered any more: the picture stayed black. NDL plays the stream
 * instead: its AUs, which come ahead of playback, wait in sq, and each frame the app releases feeds them up to that
 * frame, as a protocol 1 client does. Without NDL the client is told, and decodes in software. */
static int gave_up;
static void sf_check(void)
{
	char msg[160] = "";
	if (!sf_mode || !sf_load_failed())
		return;
	sf_unload();
	sf_mode = 0;
	int rc = ndl_open(&last_open, msg, sizeof(msg));
	ndl_ahead = !rc;
	LOG("Starfish failed after the OPEN: NDL %d %s", rc, msg);
	if (rc) {
		sq_drop();
		memset(&info, 0, sizeof(info)); /* or every AU tried the Load again, which holds this thread up */
		char why[160];
		if (!caps.ndl_v2_ok && !starfish_ready(why, sizeof(why)))
			caps_write("none");
		gave_up = 1;
	} else if (area.w > 0 && area.h > 0)
		area_changed();
}

/* the pipeline this client took over shows nothing of its size: a fresh one, with what the client sent so far */
static void resize_check(int cl)
{
	if (!sf_mode || !sf_resize_failed())
		return;
	if (cl >= 0)
		fresh_exec(cl, &last_open);
	sf_unload(); /* no client, or the re-exec failed */
	sf_mode = 0;
	gave_up = cl >= 0;
}

static void ahead_due(long long due, int64_t pts)
{
	int n = sq_n > 0;
	for (int i = 0; i < sq_n; i++)
		if (sq[i].due == pts)
			n = i + 1;
	next_due = smooth_due(due);
	for (int i = 0; i < n; i++) {
		feed_msg(sq[i].buf, sq[i].len);
		free(sq[i].buf);
	}
	sq_n -= n;
	memmove(sq, sq + n, sq_n * sizeof(*sq));
}

/* Mode B (proto.h): one audio track's connection on <socket>.a. A new connection waits for its AOPEN; if sf.c takes the
 * track, it replaces the attached one (which sf.c lets go only when it is paused: ExoPlayer pauses, flushes and
 * releases its track on a seek and makes a new one). */
static int acl = -1, acn = -1; /* attached, new */
static char *abuf;
static size_t acap;

static void aclose(int *fd, const char *why)
{
	if (*fd < 0)
		return;
	if (fd == &acl) {
		sf_audio_close();
		LOG("audio track disconnected (%s)", why);
	}
	close(*fd);
	*fd = -1;
}

static void audio_msg(int *fd)
{
	struct avd_hdr h;
	if (read_full(*fd, &h, sizeof(h)) || h.len > AVD_MAX_PAYLOAD) {
		aclose(fd, "closed");
		return;
	}
	if (h.len + 16 > acap) {
		void *n = realloc(abuf, h.len + 65536);
		if (!n) {
			aclose(fd, "out of memory");
			return;
		}
		abuf = n;
		acap = h.len + 65536;
	}
	if (h.len && read_full(*fd, abuf, h.len)) {
		aclose(fd, "short message");
		return;
	}
	if (fd == &acn) {
		if (h.type != AVD_AOPEN) {
			aclose(fd, "no AOPEN");
			return;
		}
		struct avd_aopen o = {0};
		memcpy(&o, abuf, h.len < sizeof(o) ? h.len : sizeof(o));
		char msg[160];
		int rc = sf_mode ? sf_audio_open(&o, msg, sizeof(msg)) : (snprintf(msg, sizeof(msg), "no Starfish stream"), -1);
		sf_check();
		LOG("AOPEN %u Hz %u ch encoding %u -> %d %s", o.rate, o.channels, o.encoding, rc, msg);
		reply(acn, rc, msg);
		if (rc) {
			close(acn);
		} else {
			if (acl >= 0)
				close(acl); /* sf.c already let it go */
			acl = acn;
		}
		acn = -1;
		return;
	}
	switch (h.type) {
		case AVD_AFEED:
			sf_audio_feed(abuf, h.len);
			break;
		case AVD_APLAY:
			LOG("audio track: play");
			sf_audio_play();
			break;
		case AVD_APAUSE:
			LOG("audio track: pause");
			sf_audio_pause();
			break;
		case AVD_AFLUSH:
			LOG("audio track: flush");
			sf_audio_flush();
			break;
		default:
			LOG("unknown audio message %u", h.type);
	}
}

static void reply_hello(int fd)
{
	char why[160], msg[60];
	int sf = starfish_ready(why, sizeof(why));
	if (sf)
		snprintf(msg, sizeof(msg), "atlvdec 2 starfish %s", sf_codecs());
	else
		snprintf(msg, sizeof(msg), "atlvdec 2 %s", caps.ndl_v2_ok ? "ndl h264 hevc" : "none");
	reply(fd, 0, msg);
}

/* TERM/INT/HUP: leave the main loop and unload. If an NDL/Starfish call never returns (seen on the TV 2026-10-27:
 * NDL_DirectMediaUnload hung in a FLUSH, the helper ignored the wrapper's TERM and kept the decoder, so the next
 * player got "Fail to acquire SUB_SCALER resource"), SIGALRM's default action ends the process after 5 s and the
 * media server frees the decoder of a dead client. */
static void on_term(int s)
{
	(void)s;
	quit = 1;
	alarm(5);
}

int main(int argc, char **argv)
{
	/* atlcbe, the web engine helper (atlcbe/atlcbe.cc): `bin/run --atlcbe=<socket> ...` and the engine's own
	 * subprocesses (`--type=...`) run in this exe, the one the app's luna role names (LG's media player needs it). */
	for (int i = 1; i < argc; i++)
		if (!strncmp(argv[i], "--atlcbe=", 9) || !strncmp(argv[i], "--type=", 7)) {
			char so[1024];
			ssize_t n = readlink("/proc/self/exe", so, sizeof(so) - 20);
			so[n > 0 ? n : 0] = '\0';
			char *sl = strrchr(so, '/');
			strcpy(sl ? sl + 1 : so, "libatlcbe.so");
			void *h = dlopen(so, RTLD_NOW | RTLD_GLOBAL);
			int (*m)(int, char **) = h ? (int (*)(int, char **))dlsym(h, "atlcbe_main") : NULL;
			if (!m) {
				fprintf(stderr, "atlvdec: %s: %s\n", so, dlerror());
				return 127;
			}
			return m(argc, argv);
		}
	/* Installed as the app's bin/run (the exe named in the app's luna-service2 role, like ChromeWEBOS cnrun): LG's
	 * media pipeline shows a player's picture only when its process exe is the app's bin/run. As
	 * /media/developer/webosatl/bin/atlvdec the Starfish video was decoded and presented but stayed black
	 * (TV 2026-11-02, SmartTube). Started by SAM (argv[1] is not a socket path): exec the wrapper script bin/run.sh,
	 * which starts this exe again as the helper with the socket path. */
	{
		const char *b = strrchr(argv[0], '/');
		b = b ? b + 1 : argv[0];
		if (!strcmp(b, "run") && (argc < 2 || argv[1][0] != '/')) {
			char sh[1024];
			snprintf(sh, sizeof(sh), "%s.sh", argv[0]);
			char *av[argc + 3];
			av[0] = "sh";
			av[1] = sh;
			for (int i = 1; i < argc; i++) av[i + 1] = argv[i];
			av[argc + 1] = NULL;
			execv("/bin/sh", av);
			perror("atlvdec: exec /bin/sh run.sh");
			return 127;
		}
	}
	if (argc < 2) {
		fprintf(stderr, "usage: atlvdec <socket-path>\n");
		return 2;
	}
	setvbuf(stderr, NULL, _IOLBF, 0);
	struct sigaction sa = {.sa_handler = on_term};
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
	signal(SIGPIPE, SIG_IGN);

	g_argv = argv;
	struct sockaddr_un a = {.sun_family = AF_UNIX};
	snprintf(a.sun_path, sizeof(a.sun_path), "%s", argv[1]);
	int ls = -1, inherited_cl = -1;
	struct avd_open pend;
	int have_pend = 0;
	FILE *more = NULL; /* and what came after it (sq_write) */
	if (getenv("ATLVDEC_LISTEN_FD")) { /* re-exec'd by fresh_exec: same socket, same client, its OPEN */
		ls = atoi(getenv("ATLVDEC_LISTEN_FD"));
		inherited_cl = getenv("ATLVDEC_CLIENT_FD") ? atoi(getenv("ATLVDEC_CLIENT_FD")) : -1;
		const char *pp = getenv("ATLVDEC_PENDING_OPEN");
		FILE *f = pp ? fopen(pp, "rb") : NULL;
		if (f) {
			memset(&pend, 0, sizeof(pend));
			have_pend = fread(&pend, sizeof(pend), 1, f) == 1;
			more = f;
		}
		if (pp)
			unlink(pp);
		unsetenv("ATLVDEC_LISTEN_FD"), unsetenv("ATLVDEC_CLIENT_FD"), unsetenv("ATLVDEC_PENDING_OPEN");
		fcntl(ls, F_SETFD, FD_CLOEXEC);
		if (inherited_cl >= 0)
			fcntl(inherited_cl, F_SETFD, FD_CLOEXEC);
		LOG("fresh process: listening on %s (appid %s), client %s", a.sun_path, getenv("APPID") ? getenv("APPID") : "-",
		    inherited_cl >= 0 ? "kept" : "none");
	} else {
		ls = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
		unlink(a.sun_path);
		if (ls < 0 || bind(ls, (struct sockaddr *)&a, sizeof(a)) || listen(ls, 4)) {
			LOG("cannot listen on %s: %s", a.sun_path, strerror(errno));
			return 1;
		}
		chmod(a.sun_path, 0777);
		LOG("listening on %s (appid %s)", a.sun_path, getenv("APPID") ? getenv("APPID") : "-");
	}
	g_ls = ls;
	{
		/* Mode B: <socket>.a for the app's audio track, <socket>.clock for its position */
		struct sockaddr_un aa = {.sun_family = AF_UNIX};
		char ck[sizeof(aa.sun_path) + 8];
		snprintf(aa.sun_path, sizeof(aa.sun_path), "%s.a", argv[1]);
		snprintf(ck, sizeof(ck), "%s.clock", argv[1]);
		if (getenv("ATLVDEC_ALISTEN_FD")) {
			g_als = atoi(getenv("ATLVDEC_ALISTEN_FD"));
			unsetenv("ATLVDEC_ALISTEN_FD");
			fcntl(g_als, F_SETFD, FD_CLOEXEC);
		} else if (strlen(argv[1]) + 2 < sizeof(aa.sun_path)) {
			g_als = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
			unlink(aa.sun_path);
			if (g_als < 0 || bind(g_als, (struct sockaddr *)&aa, sizeof(aa)) || listen(g_als, 4)) {
				LOG("cannot listen on %s: %s (no Mode B)", aa.sun_path, strerror(errno));
				if (g_als >= 0)
					close(g_als);
				g_als = -1;
			} else {
				chmod(aa.sun_path, 0777);
			}
		}
		if (g_als >= 0)
			sf_audio_clock_file(ck);
	}
	ssguard_start(a.sun_path, getenv("APPID")); /* screen saver guard while a video plays (ssguard.c) */
	if (getenv("ATLVDEC_GUARD_ONLY")) { /* hardware video is off for this app: only the guard, for FLAG_KEEP_SCREEN_ON */
		signal(SIGTERM, SIG_DFL);
		signal(SIGINT, SIG_DFL);
		for (;;)
			pause();
	}
	caps_probe();
	/* webOS 3.9: the picture through ACB works, but paired Starfish audio
	 * repeatedly starves. Use the ordinary AudioTrack output unless the
	 * setting says otherwise. */
	if (caps.webos == 3 && legacy_plane() && getenv("ATLVDEC_SF_AUDIO") == NULL) {
		setenv("ATLVDEC_SF_AUDIO", "0", 0);
		LOG("legacy webOS 3 ACB: defaulting to separate AudioTrack output");
	}
#ifndef NDL_STUB
	/* load libplayerAPIs and query the decoders now (~0.65 s on a 43UR7500): ATL waits only 300 ms for the HELLO
	 * reply, and a first probe inside reply_hello missed that and sent VP9 to FFmpeg (seen on the TV 2026-11-02) */
	if (strcmp(backend_env(), "ndl") && caps.jail_ok) {
#else
	if (strcmp(backend_env(), "ndl") && caps.jail_ok && getenv("ATLVDEC_CAPS")) {
#endif
		char why[160];
		if (sf_available(legacy_plane(), why, sizeof(why)))
			LOG("starfish: not available at start (%s)", why);
	}
	{
		char why[160];
		int sf = starfish_ready(why, sizeof(why));
		caps_write(sf ? "starfish" : caps.ndl_v2_ok ? "ndl" : "none");
	}
	const char *early = getenv("ATLVDEC_EARLY");
#ifndef NDL_STUB
	if (!early || strcmp(early, "0"))
#else
	if (early && !strcmp(early, "1"))
#endif
		if (!sdl_done++) {
			sdl_setup();
			/* NDL init now too (~0.5 s), so OPEN only has to load */
			char msg[160];
			/* ATL-window binding: NDL init exports the window, so it waits for the ATL window (first OPEN) */
			if (getenv("APPID") && caps.ndl_v2_ok && !atlwin_file() && !own_video_win() && !ndl_resolve(msg, sizeof(msg))) {
				int rc = p_Init(getenv("APPID"), release_cb);
				LOG("NDL_DirectMediaInit(%s) = %d%s%s", getenv("APPID"), rc, rc ? " " : "", rc ? err() : "");
				ndl_inited = rc == 0;
			}
		}

	int cl = inherited_cl;
	size_t cap = 0;
	char *buf = NULL;
	if (cl >= 0 && have_pend) {
		LOG("OPEN (handed over) codec=%u %ux%u (protocol 2)", pend.codec, pend.width, pend.height);
		int c = more ? fgetc(more) : EOF;
		if (c != EOF)
			ungetc(c, more), answered = 1;
		do_open(cl, &pend);
		if (answered && !sf_mode)
			gave_up = 1; /* it feeds ahead, as Starfish takes it: it goes on in software */
		else if (answered)
			sq_read(more);
		answered = 0;
	}
	if (more)
		fclose(more);
	while (!quit) {
		struct pollfd p[5] = {{ls, POLLIN, 0}, {cl, POLLIN, 0}, {g_als, POLLIN, 0}, {acl, POLLIN, 0}, {acn, POLLIN, 0}};
		int to = sdl_on || (area_set && area_step < 3) || getenv("ATLVDEC_AREA_FILE") ? 20 : linger_on ? 100 : -1;
		int pw = pq_run();
		if (pw >= 0 && (to < 0 || pw < to))
			to = pw;
		int sw = sf_mode ? (sq_n ? 10 : sf_wait_ms()) : -1;
		if (sw >= 0 && (to < 0 || sw < to))
			to = sw;
		if (to < 0 && !sf_mode && loaded)
			to = 1000; /* ndl_guard */
		int n = poll(p, 5, to); /* negative fds are skipped */
		pq_run();
		if (sf_mode) {
			sq_run();
			sf_tick();
			resize_check(cl);
			sf_check();
		}
		if (gave_up && cl >= 0) {
			reply(cl, -5, "the TV's player failed");
			shutdown(cl, SHUT_RDWR); /* its end is read below */
		}
		gave_up = 0;
		linger_tick();
		ndl_guard();
		area_tick();
		area_file_tick();
		sdl_pump();
		if (n < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (acl >= 0 && !sf_audio_alive())
			aclose(&acl, "its pipeline is gone");
		if (n > 0 && g_als >= 0 && (p[2].revents & POLLIN)) {
			int c = accept4(g_als, NULL, NULL, SOCK_CLOEXEC);
			if (c >= 0) {
				aclose(&acn, "replaced before its AOPEN");
				acn = c;
			}
		}
		if (n > 0 && acl >= 0 && p[3].fd == acl && (p[3].revents & (POLLIN | POLLHUP | POLLERR)))
			audio_msg(&acl);
		if (n > 0 && acn >= 0 && p[4].fd == acn && (p[4].revents & (POLLIN | POLLHUP | POLLERR)))
			audio_msg(&acn);
		if (p[0].revents & POLLIN) {
			int c = accept4(ls, NULL, NULL, SOCK_CLOEXEC);
			if (c >= 0) {
				if (cl >= 0) {
					pq_drop();
					sq_drop();
					next_due = 0;
					unload_later("new client replaces the current stream");
					close(cl);
				}
				cl = c;
				LOG("client connected");
			}
			continue;
		}
		if (cl < 0 || p[1].fd != cl || !(p[1].revents & (POLLIN | POLLHUP | POLLERR)))
			continue;
		struct avd_hdr h;
		if (read_full(cl, &h, sizeof(h)) || h.len > AVD_MAX_PAYLOAD) {
			LOG("client disconnected");
			atlwin_region_off();
			pq_drop();
			sq_drop();
			pace_log();
			st.last_ns = 0;
			next_due = 0;
			unload_later("disconnect");
			close(cl);
			cl = -1;
			continue;
		}
		if (h.len + 64 > cap) {
			void *n = realloc(buf, h.len + 65536);
			if (!n) { /* keep the old buffer; this client sent more than we can hold */
				LOG("out of memory for a %u byte message: client dropped", h.len);
				sq_drop();
				unload_later("out of memory");
				close(cl);
				cl = -1;
				continue;
			}
			buf = n;
			cap = h.len + 65536;
		}
		if (h.len && read_full(cl, buf, h.len)) {
			LOG("client disconnected (short message)");
			sq_drop();
			sf_unload();
			sf_mode = 0;
			unload();
			close(cl);
			cl = -1;
			continue;
		}
		memset(buf + h.len, 0, 64);
		switch (h.type) {
			case AVD_OPEN: {
				struct avd_open o;
				memset(&o, 0, sizeof(o));
				memcpy(&o, buf, h.len < sizeof(o) ? h.len : sizeof(o));
				static const char *cn[] = {"?", "h264", "hevc", "vp9", "av1", "mpeg2", "vp8"};
				char dv[32] = "";
				if (o.dolby_profile)
					snprintf(dv, sizeof(dv), " Dolby Vision %u", o.dolby_profile);
				char sdrm[80] = "";
				if ((o.drm_flags & AVD_DRM_SECURE_PIPELINE) && o.drm_type[0])
					snprintf(sdrm, sizeof(sdrm), " DRM=%s/%u", o.drm_type, o.svp_version);
				LOG("OPEN codec=%s %ux%u%s%s fps %.3f transfer %u primaries %u matrix %u%s%s%s%s (protocol %d)",
				    cn[o.codec <= AVD_CODEC_MAX ? o.codec : 0], o.width, o.height, o.flags & AVD_OPEN_AHEAD ? " ahead" : "",
				    o.flags & AVD_OPEN_AUDIO ? " +audio" : "",
				    o.fps_milli / 1000.0, o.transfer, o.primaries, o.matrix, o.full_range ? " full-range" : "",
				    o.has_mastering ? " +mastering" : "", dv, sdrm, h.len > AVD_OPEN_V1_LEN ? 2 : 1);
				pq_drop();
				sq_drop();
				pace_log();
				st.last_ns = 0;
				next_due = 0;
				do_open(cl, &o);
				break;
			}
			case AVD_FEED:
				if (sf_mode || ndl_ahead)
					sf_feed_msg(buf, h.len, h.pts_us);
				else
					feed_msg(buf, h.len);
				break;
			case AVD_HELLO:
				reply_hello(cl);
				break;
			case AVD_DUE: {
				int64_t d = 0;
				memcpy(&d, buf, h.len < sizeof(d) ? h.len : sizeof(d));
				if (sf_mode)
					sf_due(d, h.pts_us);
				else if (ndl_ahead)
					ahead_due(d, h.pts_us);
				else
					next_due = smooth_due(d);
				break;
			}
			case AVD_AREA: {
				struct avd_area r = {0};
				memcpy(&r, buf, h.len < sizeof(r) ? h.len : sizeof(r));
				const char *am = getenv("ATLVDEC_AREA");
				if (am && !strcmp(am, "none"))
					LOG("AREA %d,%d %dx%d from ATL ignored (ATLVDEC_AREA=none)", r.x, r.y, r.w, r.h);
				else if (sf_mode && (r.w <= 0 || r.h <= 0)) {
					/* tv32: the SurfaceView is not shown (ATL sends an empty area): no region, the hole closes */
					LOG("AREA empty from ATL: video hidden");
					sf_area(0, 0, 0, 0);
				} else if (r.w > 0 && r.h > 0) {
					area = r;
					if (sf_mode)
						sf_area(r.x, r.y, r.w, r.h);
					else
						area_changed();
				}
				break;
			}
			case AVD_FLUSH:
				LOG("FLUSH");
				if (sf_mode) {
					sq_drop();
					sf_flush();
					break;
				}
				pq_drop();
				sq_drop();
				next_due = 0;
				smooth_reset();
				unload();
				if (info.video.type) /* 0: the stream has no decoder (sf_check) */
					load();
				break;
			case AVD_CLOSE:
				LOG("CLOSE");
				atlwin_region_off();
				if (sf_mode) {
					sq_run();
					sq_drop();
					unload_later("CLOSE");
					break;
				}
				for (int i = 0; i < pq_n; i++) /* end of stream: the last AUs at once */
					do_feed(pq[i].buf, pq[i].len, pq[i].due, pq[i].recv);
				pq_drop();
				pace_log();
				st.last_ns = 0;
				next_due = 0;
				unload_later("CLOSE");
				break;
			default:
				LOG("unknown message %u", h.type);
		}
	}
	sf_unload();
	unload();
	if (ndl_inited) {
		int rc = p_Quit();
		LOG("NDL_DirectMediaQuit() = %d", rc);
	}
	unlink(a.sun_path);
	if (g_als >= 0) {
		char ap[sizeof(a.sun_path) + 4];
		snprintf(ap, sizeof(ap), "%s.a", a.sun_path);
		unlink(ap);
	}
	atlwin_region_off(); /* region on exit too (TERM from run.sh: no CLOSE) */
	LOG("exit");
	return 0;
}
