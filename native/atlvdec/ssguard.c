/* ssguard.c: screen saver guard while a hardware video plays.
 * webOS starts its screen saver ~2-3 min after the last key press, also while a video plays in an app that is not
 * LG's. tvpower asks registered clients first (registerScreenSaverRequest) and only honours answers sent on the same
 * luna connection, with clientName = the app id and the request's timestamp. A child process does that: one luna
 * handle (libhelpers if present, else its own: anonymous, then a com.webos.media.client.* name), registered only
 * while the state file says the Starfish pipeline plays (as Kodi: inhibit at play, uninhibit at stop/pause), and on
 * every request it answers ack false while playing, ack true otherwise. Same approach as the WebOS-Chromium launcher
 * (cnrun.c screensaver_guard). ATLVDEC_NOSS=1: off. Lines go to stderr (vdec.log) as "atlvdec: screensaver: ...". */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include "ssguard.h"

typedef struct LSHandle LSHandle;
typedef struct LSMessage LSMessage;
typedef struct {
	int error_code;
	char *message;
	const char *file;
	int line;
	const char *func;
	char pad[64];
} SSErr;
typedef bool (*SSFilter)(LSHandle *, LSMessage *, void *);
typedef struct {
	SSFilter cb;
	void *ud;
	void *unknown;
	int multiple;
	int pub;
	unsigned long tok;
} SSHCtx; /* libhelpers' HContext */

static bool (*ss_reg)(const char *, LSHandle **, void *), (*ss_attach)(LSHandle *, void *, void *);
static bool (*ss_call)(LSHandle *, const char *, const char *, SSFilter, void *, unsigned long *, void *);
static bool (*ss_err_init)(void *);
static void (*ss_err_free)(void *);
static const char *(*ss_payload)(LSMessage *);
static int (*ss_hcall)(const char *, const char *, SSHCtx *);
static const char *(*ss_hmsg)(LSMessage *);
static int (*ss_hunreg)(SSHCtx *);
static bool (*ss_cancel)(LSHandle *, unsigned long, void *);
static SSHCtx *ss_sub_ctx;
static unsigned long ss_sub_tok;
static volatile int ss_registered; /* callbacks can come on libhelpers' thread */
static volatile int ss_idle = 3;   /* seconds since something played, up to 3 */
static volatile int ss_wait;       /* seconds until a refused registration is tried again */
static int ss_via_helper, ss_logged, ss_last_reg = -1, ss_last_ack = -1;
static LSHandle *ss_bus;
static char ss_state[600], ss_awake[600], ss_client[200];

/* the first 120 lines, then only changes of the guard's state (change != 0) */
#define SSL(...) SSLC(0, __VA_ARGS__)
#define SSLC(change, ...)                                                \
	do {                                                             \
		if (ss_logged++ < 120 || (change)) {                     \
			fprintf(stderr, "atlvdec: screensaver: " __VA_ARGS__); \
			fputc('\n', stderr);                             \
		}                                                        \
	} while (0)

static void ss_err_reset(SSErr *e)
{
	if (ss_err_free && e->message)
		ss_err_free(e);
	memset(e, 0, sizeof *e);
	if (ss_err_init)
		ss_err_init(e);
}

static const char *ss_text(LSMessage *m)
{
	const char *p = ss_via_helper ? ss_hmsg(m) : ss_payload(m);
	return p ? p : "";
}

static bool ss_drop(LSHandle *h, LSMessage *m, void *u)
{
	(void)h, (void)u;
	SSL("answer reply %.160s", ss_text(m));
	return true;
}

static int ss_send(const char *uri, const char *payload, SSFilter cb, int multiple)
{
	if (ss_via_helper) {
		SSHCtx *c = calloc(1, sizeof *c); /* kept: the helper hands it back on every reply */
		if (!c)
			return 0;
		c->cb = cb, c->multiple = multiple, c->pub = 1;
		if (ss_hcall(uri, payload, c) != 0) {
			free(c);
			return 0;
		}
		if (multiple)
			ss_sub_ctx = c;
		return 1;
	}
	SSErr e;
	memset(&e, 0, sizeof e);
	if (ss_err_init)
		ss_err_init(&e);
	unsigned long tok = 0;
	int ok = ss_call(ss_bus, uri, payload, cb, NULL, &tok, &e);
	if (!ok)
		SSL("%s failed: %s", uri, e.message ? e.message : "?");
	else if (multiple)
		ss_sub_tok = tok;
	ss_err_reset(&e);
	return ok;
}

static int ss_flag(const char *path)
{
	int on = 0;
	FILE *f = fopen(path, "r");
	if (f) {
		if (fscanf(f, "%d", &on) != 1)
			on = 0;
		fclose(f);
	}
	return on;
}

/* a hardware video plays, or the app keeps the screen on (ATL writes <socket>.awake: FLAG_KEEP_SCREEN_ON, wake locks) */
static int ss_playing(void)
{
	return ss_flag(ss_state) || ss_flag(ss_awake);
}

static void ss_drop_subscription(void)
{
	if (ss_via_helper) {
		if (ss_sub_ctx && ss_hunreg)
			ss_hunreg(ss_sub_ctx);
		ss_sub_ctx = NULL; /* leaked on purpose */
	} else if (ss_sub_tok && ss_cancel) {
		SSErr e;
		memset(&e, 0, sizeof e);
		if (ss_err_init)
			ss_err_init(&e);
		ss_cancel(ss_bus, ss_sub_tok, &e);
		ss_err_reset(&e);
		ss_sub_tok = 0;
	}
}

static void ss_unregister(void)
{
	if (!ss_registered)
		return;
	ss_drop_subscription();
	ss_registered = 0;
	ss_last_reg = ss_last_ack = -1;
	SSLC(1, "unregistered (nothing playing)");
}

static bool ss_on_request(LSHandle *h, LSMessage *m, void *u)
{
	(void)h, (void)u;
	const char *p = ss_text(m);
	SSL("request %.200s", p);
	const char *t = strstr(p, "\"timestamp\"");
	if (!t)
		return true;
	t = strchr(t + 11, ':');
	if (!t)
		return true;
	t++;
	while (*t == ' ')
		t++;
	char ts[64];
	size_t n = 0;
	if (*t == '"') {
		ts[n++] = *t++;
		while (*t && *t != '"' && n < sizeof ts - 2)
			ts[n++] = *t++;
		if (*t == '"')
			ts[n++] = '"';
	} else
		while (*t >= '0' && *t <= '9' && n < sizeof ts - 1)
			ts[n++] = *t++;
	ts[n] = 0;
	if (!n)
		return true;
	/* a short stop (the next item, a seek, late audio) is not the end: the screen saver would stay over what comes next */
	int playing = ss_playing() || ss_idle < 3;
	char resp[400];
	snprintf(resp, sizeof resp, "{\"clientName\":\"%s\",\"ack\":%s,\"timestamp\":%s}", ss_client,
	         playing > 0 ? "false" : "true", ts);
	SSLC(playing != ss_last_ack, "answer %s (playing %d)", resp, playing);
	ss_last_ack = playing;
	ss_send("luna://com.webos.service.tvpower/power/responseScreenSaverRequest", resp, ss_drop, 0);
	return true;
}

static bool ss_on_register(LSHandle *h, LSMessage *m, void *u)
{
	const char *p = ss_text(m);
	if (strstr(p, "\"timestamp\""))
		return ss_on_request(h, m, u);
	/* refused, or the TV's service went away: try again in 5 s */
	const char *r = strstr(p, "\"returnValue\"");
	r = r ? strchr(r, ':') : NULL;
	int ok = !r || strncmp(r + 1 + strspn(r + 1, " "), "false", 5);
	SSLC(ok != ss_last_reg, "register reply %.200s", p);
	ss_last_reg = ok;
	if (!ok) {
		ss_wait = 5;
		ss_registered = 0;
	}
	return true;
}

static void ss_child(pid_t parent)
{
	signal(SIGTERM, SIG_DFL), signal(SIGINT, SIG_DFL), signal(SIGHUP, SIG_DFL), signal(SIGPIPE, SIG_IGN);
	void *G = dlopen("libglib-2.0.so.0", RTLD_NOW);
	void *ctx = NULL;
	int (*iter)(void *, int) = NULL;
	void *H = dlopen("libhelpers.so.2", RTLD_NOW);
	if (!H)
		H = dlopen("libhelpers.so", RTLD_NOW);
	if (H) {
		*(void **)&ss_hcall = dlsym(H, "HLunaServiceCall");
		*(void **)&ss_hmsg = dlsym(H, "HLunaServiceMessage");
		*(void **)&ss_hunreg = dlsym(H, "HUnregisterServiceCallback");
		if (ss_hcall && ss_hmsg) {
			ss_via_helper = 1;
			SSL("using libhelpers");
		}
	}
	if (!ss_via_helper) {
		void *Ls = dlopen("libluna-service2.so.3", RTLD_NOW);
		if (!Ls || !G) {
			SSL("luna/glib not found");
			_exit(0);
		}
		*(void **)&ss_reg = dlsym(Ls, "LSRegister");
		*(void **)&ss_attach = dlsym(Ls, "LSGmainAttach");
		*(void **)&ss_call = dlsym(Ls, "LSCall");
		*(void **)&ss_payload = dlsym(Ls, "LSMessageGetPayload");
		*(void **)&ss_cancel = dlsym(Ls, "LSCallCancel");
		*(void **)&ss_err_init = dlsym(Ls, "LSErrorInit");
		*(void **)&ss_err_free = dlsym(Ls, "LSErrorFree");
		void *(*ctx_new)(void) = dlsym(G, "g_main_context_new");
		void *(*loop_new)(void *, int) = dlsym(G, "g_main_loop_new");
		*(void **)&iter = dlsym(G, "g_main_context_iteration");
		if (!ss_reg || !ss_attach || !ss_call || !ss_payload || !ctx_new || !loop_new || !iter) {
			SSL("luna symbols missing");
			_exit(0);
		}
		const char *shortid = strrchr(ss_client, '.') ? strrchr(ss_client, '.') + 1 : ss_client;
		char name[200];
		snprintf(name, sizeof name, "com.webos.media.client.%s.ss%d", shortid, (int)getpid());
		const char *tries[2] = {NULL, name};
		for (int i = 0; i < 2 && !ss_bus; i++) {
			SSErr e;
			memset(&e, 0, sizeof e);
			if (ss_err_init)
				ss_err_init(&e);
			LSHandle *hh = NULL;
			if (ss_reg(tries[i], &hh, &e) && hh) {
				ss_bus = hh;
				SSL("luna handle %s", tries[i] ? tries[i] : "(anonymous)");
			} else
				SSL("register %s refused: %d %s", tries[i] ? tries[i] : "(anonymous)", e.error_code,
				    e.message ? e.message : "?");
			ss_err_reset(&e);
		}
		if (!ss_bus)
			_exit(0);
		ctx = ctx_new();
		void *loop = loop_new(ctx, 0);
		SSErr e;
		memset(&e, 0, sizeof e);
		if (ss_err_init)
			ss_err_init(&e);
		if (!ss_attach(ss_bus, loop, &e)) {
			SSL("attach failed: %s", e.message ? e.message : "?");
			_exit(0);
		}
		ss_err_reset(&e);
	}
	char reg[300];
	snprintf(reg, sizeof reg, "{\"subscribe\":true,\"clientName\":\"%s\"}", ss_client);
	int tick = 0;
	while (getppid() == parent) {
		if (iter && ctx)
			for (int n = 0; n < 16 && iter(ctx, 0); n++) {
			}
		if (++tick % 10 == 0) { /* once a second */
			if (ss_wait > 0)
				ss_wait--;
			if (ss_playing() > 0) {
				ss_idle = 0;
				if (!ss_registered && !ss_wait) {
					ss_drop_subscription(); /* a refused one */
					ss_registered = 1; /* before the call: its reply can come first */
					SSL("registering (video playing, or the app keeps the screen on)");
					if (!ss_send("luna://com.webos.service.tvpower/power/registerScreenSaverRequest", reg,
					             ss_on_register, 1))
						ss_registered = 0;
				}
			} else if (ss_idle < 3 && ++ss_idle >= 3) {
				ss_unregister();
			}
		}
		usleep(100 * 1000);
	}
	ss_unregister();
	unlink(ss_state);
	unlink(ss_awake);
	_exit(0);
}

static char state_path[600];

void ssguard_start(const char *socket_path, const char *appid)
{
	if (!socket_path || !appid || !*appid)
		return;
	snprintf(state_path, sizeof state_path, "%s.playing", socket_path);
	const char *off = getenv("ATLVDEC_NOSS");
	if (off && !strcmp(off, "1"))
		return;
	if (getenv("ATLVDEC_SSG_PID")) /* re-exec'd (fresh process): the guard of the first exec still runs */
		return;
	snprintf(ss_state, sizeof ss_state, "%s", state_path);
	snprintf(ss_awake, sizeof ss_awake, "%s.awake", socket_path);
	unlink(ss_awake); /* the last run's */
	snprintf(ss_client, sizeof ss_client, "%s", appid);
	ssguard_state(0);
	pid_t parent = getpid();
	pid_t pid = fork();
	if (pid == 0)
		ss_child(parent);
	if (pid > 0) {
		char b[16];
		snprintf(b, sizeof b, "%d", (int)pid);
		setenv("ATLVDEC_SSG_PID", b, 1);
		fprintf(stderr, "atlvdec: screensaver guard pid %d\n", (int)pid);
	}
}

void ssguard_state(int playing)
{
	static int last = -1;
	if (!state_path[0] || playing == last)
		return;
	last = playing;
	char tmp[620];
	snprintf(tmp, sizeof tmp, "%s.tmp", state_path);
	FILE *f = fopen(tmp, "w");
	if (!f)
		return;
	fprintf(f, "%d\n", playing);
	fclose(f);
	rename(tmp, state_path);
}
