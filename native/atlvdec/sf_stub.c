/* Bench stand-in for libplayerAPIs (StarfishMediaAPIs), linked into atlvdec-stub with -rdynamic (sf.c -DSF_STUB).
 * Models what sf.c relies on: a pipeline clock that starts at 0 on the first Play, stops on Pause and runs on Play;
 * frames presented when the clock reaches their pts (in pts order), late ones (> 20 ms behind) dropped; Feed
 * replies "Ok" / "BufferFull" (more than SFSTUB_CAP frames buffered, default 90); FRAMEREADY (type 0) with the
 * presented pts, sent as a frame is presented, at most every 200 ms, and the sink's displayed/dropped counters (49/48); loadCompleted; UnloadCompleted (23).
 * SFSTUB_LOG=<file>: one line per frame, "P|D <content pts us> <presented CLOCK_MONOTONIC ns>" (D = dropped); the
 * content pts is read from bytes 5..12 of the AU (sftest.py writes it there; it is not in the Feed payload).
 * SFSTUB_RATE=<r>: the pipeline clock runs r times as fast as CLOCK_MONOTONIC (default 1).
 * Audio (esData 2, Mode B; the Load's pcmInfo gives rate and channels): pieces are played when the clock reaches their
 * pts; each sample of the first channel equal to SFSTUB_MARK (default 0x7000) logs "M <ns it played>" (late pieces,
 * clock > 20 ms past them, "L"), and "BufferFull" past SFSTUB_ACAP_MS (default 1000) of audio queued. With "AC3" or
 * "AC3 PLUS" in the Load, pieces are AC-3 sync frames whose bytes 8..15 hold the content sample of the frame's first
 * sample (avbclient's fake frames): "M" is logged where a content second starts in them.
 * The decoder: SFSTUB_DEC_FPS=<n> decodes at most n frames a second, in the order they were fed (default 0: at once);
 * while paused it decodes only until two frames wait to be shown (GStreamer's preroll). A frame below the segment's
 * start (the Load's ptsToDecode, setTimeToDecode's "position" unless SFSTUB_TTD=0, Seek) is decoded and not shown
 * ("C <content pts>"). SFSTUB_PREROLL=1 (default): Play starts the clock only once a decoded frame waits to be shown;
 * 0: at once. flush() empties the pipeline and pauses it, the clock stays where it was (LG's flush keeps the
 * timeline); Seek("<ms>") empties it, pauses it and moves the clock there (SFSTUB_SEEK=0: refused).
 * SFSTUB_PLAY_JUMP_MS=<n>: after a flush, the clock starts n ms ahead of where it was held (the TV's pipeline: up to
 * ~210 ms, "the clock started -195 ms after Play"). SFSTUB_CB_LATE_MS=<n>: after each start of the clock, the first
 * FRAMEREADY reports come late, n ms, then n/2, n/4 ... (a busy TV at a start): the helper's clock estimate, the earliest
 * report, moves after the app took its audio timestamp.
 * A size in the AU (bytes 13..16 "SIZE", then width and height as 16 bit; avbtest.au): event 4 names it when a frame of a
 * new one is shown, and "S <width> <height> <ns>" is logged. SFSTUB_RESIZE=0: a decoder that takes one size only, AUs of
 * another one are swallowed; error: it reports an error (19) instead.
 * With SFSTUB_WEBOS4 (ACB): SFSTUB_ERROR=1 reports an error before loadCompleted, SFSTUB_NEVER_LOADED=1 never sends that. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ac3.h"

typedef void (*cb_t)(int type, long long num, const char *str, void *ctx);

static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static pthread_t th;
static int running, playing, loaded_once;
static cb_t cb;
static void *cb_ctx;
static uint32_t dqs[4096], qs[4096], size_dec, size_shown; /* width << 16 | height, 0: the AU says nothing */
static int64_t q[4096], qc[4096]; /* decoded frames: pts (ns, sorted) and the content pts the test put in the AU (us) */
static int qn, cap = 90;
static int64_t dq[4096], dqc[4096]; /* fed, not decoded yet (feed order) */
static int dqn, dec_fps, preroll = 1, want_play;
static uint32_t size_new;
static int size_error;
static double dec_credit;
static int64_t seg_start_ns, dec_last_ns;
static int jump_pending; /* a flush came: the next start of the clock jumps (SFSTUB_PLAY_JUMP_MS) */
static int cb_n;         /* FRAMEREADY reports since the clock last started (SFSTUB_CB_LATE_MS) */

static int64_t base_ns, start_ns; /* pipeline clock: base + (now - start) * rate while playing */
static double rate = 1.0;
static FILE *lf;
static long long n_disp, n_drop;
struct apiece {
	int64_t pts;
	int16_t *s;
	int frames, len;
};
static struct apiece aq[1024];
static int aqn, a_rate = 48000, a_ch = 2, a_enc = 1;
static int64_t aq_dur_ns(void)
{
	int64_t d = 0;
	for (int i = 0; i < aqn; i++)
		d += aq[i].frames * 1000000000LL / a_rate;
	return d;
}

#define S(...) fprintf(stderr, "  [sf-stub] " __VA_ARGS__)

static int64_t now_ns(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000000LL + t.tv_nsec;
}
static int64_t clock_at(int64_t now) { return playing ? base_ns + (int64_t)((now - start_ns) * rate) : base_ns; }
static void clock_starts(int64_t now)
{
	start_ns = now;
	playing = 1;
	cb_n = 0;
	if (jump_pending) {
		const char *j = getenv("SFSTUB_PLAY_JUMP_MS");
		base_ns += (j ? atoll(j) : 0) * 1000000LL;
		jump_pending = 0;
	}
}

static void *presenter(void *arg)
{
	(void)arg;
	int64_t last_fr = now_ns(), last_pts = 0;
	int sent_loaded = 0;
	struct { int on; int64_t due, pts; long long d, dr; } pend = {0}; /* a late FRAMEREADY report */
	const char *cl = getenv("SFSTUB_CB_LATE_MS");
	int64_t cb_late_ns = cl ? atoll(cl) * 1000000LL : 0;
	while (1) {
		usleep(1000);
		int64_t now = now_ns();
		pthread_mutex_lock(&m);
		if (!running) {
			pthread_mutex_unlock(&m);
			break;
		}
		cb_t c = cb;
		void *x = cb_ctx;
		/* the decoder */
		if (dec_fps > 0)
			dec_credit += (now - dec_last_ns) * dec_fps / 1e9;
		dec_last_ns = now;
		while (dqn && (dec_fps <= 0 || dec_credit >= 1) && (playing || qn < 2)) {
			int64_t pts = dq[0], cpts = dqc[0];
			uint32_t sz = dqs[0];
			memmove(dqs, dqs + 1, (dqn - 1) * sizeof(*dqs));
			memmove(dq, dq + 1, (dqn - 1) * sizeof(*dq));
			memmove(dqc, dqc + 1, (dqn - 1) * sizeof(*dqc));
			dqn--;
			if (dec_fps > 0)
				dec_credit -= 1;
			const char *rs = getenv("SFSTUB_RESIZE");
			if (sz && !size_dec)
				size_dec = sz;
			if (sz && sz != size_dec && rs) {
				if (!strcmp(rs, "error") && !size_error)
					size_error = 1;
				continue;
			}
			if (pts < seg_start_ns) {
				if (lf)
					fprintf(lf, "C %lld %lld\n", (long long)cpts, (long long)now);
				continue;
			}
			int i = qn;
			while (i > 0 && q[i - 1] > pts)
				i--;
			memmove(q + i + 1, q + i, (qn - i) * sizeof(*q));
			memmove(qc + i + 1, qc + i, (qn - i) * sizeof(*qc));
			memmove(qs + i + 1, qs + i, (qn - i) * sizeof(*qs));
			qs[i] = sz;
			q[i] = pts;
			qc[i] = cpts;
			qn++;
		}
		if (dec_fps > 0 && dec_credit > 2)
			dec_credit = 2;
		if (want_play && !playing && (!preroll || qn)) { /* the clock starts once a frame can be shown */
			clock_starts(now);
			want_play = 0;
		}
		int64_t clk = clock_at(now);
		int fr = 0;
		while (playing && qn && q[0] <= clk) {
			int64_t pts = q[0], cpts = qc[0];
			uint32_t sz = qs[0];
			memmove(qs, qs + 1, (qn - 1) * sizeof(*qs));
			memmove(q, q + 1, (qn - 1) * sizeof(*q));
			memmove(qc, qc + 1, (qn - 1) * sizeof(*qc));
			qn--;
			/* the exact instant the clock passed this pts */
			int64_t at = start_ns + (int64_t)((pts - base_ns) / rate);
			int late = clk - pts > 20000000LL && at < now - 20000000LL;
			if (late)
				n_drop++;
			else
				n_disp++;
			if (lf)
				fprintf(lf, "%c %lld %lld\n", late ? 'D' : 'P', (long long)cpts, (long long)(late ? now : at));
			if (!late && sz && sz != size_shown) {
				size_shown = size_new = sz;
				if (lf)
					fprintf(lf, "S %u %u %lld\n", sz >> 16, sz & 0xffff, (long long)at);
			}
			last_pts = pts;
			if (!late && now - last_fr >= 200000000LL)
				fr = 1; /* FRAMEREADY for a frame as it is presented, at most every 200 ms */
		}
		while (playing && aqn && aq[0].pts <= clk) {
			struct apiece a = aq[0];
			memmove(aq, aq + 1, (aqn - 1) * sizeof(*aq));
			aqn--;
			int64_t at = start_ns + (int64_t)((a.pts - base_ns) / rate);
			int late = clk - a.pts > 20000000LL && at < now - 20000000LL;
			const char *mk = getenv("SFSTUB_MARK");
			int mark = mk ? (int)strtol(mk, NULL, 0) : 0x7000;
			if (a_enc != 1 && lf) { /* AC-3: the content sample of each frame's start is in its bytes 8..15 */
				const uint8_t *b = (const uint8_t *)a.s;
				int64_t acc = 0;
				for (int off = 0; off < a.len;) {
					uint32_t fb, k;
					if (ac3_frame(b + off, (size_t)(a.len - off), &fb, &k) || fb < 16)
						break;
					int64_t idx;
					memcpy(&idx, b + off + 8, 8);
					int64_t m0 = (idx + a_rate - 1) / a_rate * a_rate;
					if (m0 < idx + k)
						fprintf(lf, "%c %lld\n", late ? 'L' : 'M', (long long)(at + (int64_t)((acc + m0 - idx) * 1000000000LL / a_rate / rate)));
					acc += k;
					off += (int)fb;
				}
			}
			for (int f = 0; a_enc == 1 && f < a.frames; f++)
				if (a.s[f * a_ch] == mark && lf)
					fprintf(lf, "%c %lld\n", late ? 'L' : 'M', (long long)(at + (int64_t)(f * 1000000000LL / a_rate / rate)));
			free(a.s);
		}
		long long d = n_disp, dr = n_drop;
		int64_t extra = 0;
		if (fr) {
			last_fr = now;
			n_disp = n_drop = 0;
			if (cb_late_ns && cb_n < 8)
				extra = cb_late_ns >> cb_n;
			cb_n++;
		}
		uint32_t sn = size_new;
		int se = size_error == 1;
		size_new = 0;
		if (se)
			size_error = 2;
		pthread_mutex_unlock(&m);
		if (sn && c) {
			char js[80];
			snprintf(js, sizeof(js), "{\"video\":{\"width\":%u,\"height\":%u}}", sn >> 16, sn & 0xffff);
			c(4, 0, js, x);
		}
		if (se && c)
			c(19, 5, "stub: the size changed", x);
		if (!sent_loaded && c) {
			sent_loaded = 1;
			usleep(50000);
			if (getenv("SFSTUB_WEBOS4")) {
				c(0x04, 0, "{\"width\":1280}", x);
				c(0x07, 0, "{\"channels\":2}", x);
				if (getenv("SFSTUB_ERROR"))
					c(0x13, 5, "stub error", x);
				if (!getenv("SFSTUB_NEVER_LOADED")) {
					S("LOADCOMPLETED\n");
					c(0x16, 0, NULL, x);
				}
			} else
				c(1, 0, "{\"loadCompleted\":true}", x);
		}
		if (pend.on && c && (fr || now >= pend.due)) { /* a report is not overtaken by the next one */
			c(0, pend.pts, NULL, x);
			c(49, pend.d, NULL, x);
			c(48, pend.dr, NULL, x);
			pend.on = 0;
		}
		if (fr && c && extra > 1000000) {
			pend.on = 1, pend.due = now + extra, pend.pts = last_pts, pend.d = d, pend.dr = dr;
		} else if (fr && c) {
			usleep(rand() % 2000); /* callbacks arrive a little after the frame */
			c(0, last_pts, NULL, x);
			c(49, d, NULL, x);
			c(48, dr, NULL, x);
		}
	}
	return NULL;
}

/* a second object in one process kills it, as on the TV ("LSRegisterPubPriv FAILED", see sf_need_fresh) */
void _ZN17StarfishMediaAPIsC1EPKc(void *self, const char *uid)
{
	(void)self, (void)uid;
	static int n;
	const char *e = getenv("ATLVDEC_SF_SAMEPROC");
	if (n++ && !(e && !strcmp(e, "1"))) {
		S("second constructor in this process: abort\n");
		abort();
	}
}
void _ZN17StarfishMediaAPIsD1Ev(void *self) { (void)self; S("destructor\n"); }
void _ZN17StarfishMediaAPIs16notifyForegroundEv(void *self) { (void)self; }

const char *_ZN17StarfishMediaAPIs10getMediaIDEv(void *self)
{
	return "stub-media";
}

int _ZN17StarfishMediaAPIs4LoadEPKcPFvixS1_PvES2_(void *self, const char *payload, cb_t c, void *ctx)
{
	(void)self;
	S("Load %.4096s\n", payload);
	const char *no = getenv("SFSTUB_NO_LOAD"); /* 1: refuse every Load, dv: one with Dolby Vision, pcm: one with sound */
	if (no && (!strcmp(no, "dv") ? strstr(payload, "DolbyHdrInfo") : !strcmp(no, "pcm") ? strstr(payload, "pcmInfo") : payload))
		return 0;
	const char *r = getenv("SFSTUB_RATE"), *l = getenv("SFSTUB_LOG"), *cp = getenv("SFSTUB_CAP");
	pthread_mutex_lock(&m);
	rate = r ? atof(r) : 1.0;
	cap = cp ? atoi(cp) : 90;
	if (l && !lf)
		lf = fopen(l, "w");
	if (lf)
		setvbuf(lf, NULL, _IOLBF, 0);
	cb = c, cb_ctx = ctx;
	size_dec = size_shown = size_new = 0, size_error = 0;
	qn = dqn = 0, base_ns = 0, playing = 0, running = 1, want_play = 0;
	const char *df = getenv("SFSTUB_DEC_FPS"), *pr = getenv("SFSTUB_PREROLL"), *ptd = strstr(payload, "\"ptsToDecode\":");
	dec_fps = df ? atoi(df) : 0;
	preroll = pr ? atoi(pr) : 1;
	dec_credit = 0;
	dec_last_ns = now_ns();
	seg_start_ns = ptd ? atoll(ptd + 14) : 0;
	aqn = 0;
	const char *sr = strstr(payload, "\"sampleRate\":");
	a_rate = sr ? (int)(atof(sr + 13) * 1000 + 0.5) : 48000;
	a_ch = strstr(payload, "\"channelMode\":\"mono\"") ? 1 : 2;
	a_enc = strstr(payload, "\"audio\":\"AC3 PLUS\"") ? 6 : strstr(payload, "\"audio\":\"AC3\"") ? 5 : 1;
	const char *fq = strstr(payload, "\"frequency\":");
	if (a_enc != 1)
		a_rate = fq ? (int)(atof(fq + 12) * 1000 + 0.5) : 48000;
	pthread_mutex_unlock(&m);
	loaded_once = 1;
	pthread_create(&th, NULL, presenter, NULL);
	return 1;
}

#ifdef SF_STUB_COW
static unsigned cow_outstanding;
void _ZNSsD1Ev(void *str)
{
	if (!cow_outstanding)
		abort();
	free(*(char **)str);
	*(char **)str = NULL;
	cow_outstanding--;
}
#define STUB_FEED _ZN17StarfishMediaAPIs4FeedEPKc
#else
#define STUB_FEED _ZN17StarfishMediaAPIs4FeedB5cxx11EPKc
#endif
void STUB_FEED(void *sret, void *self, const char *payload)
{
	(void)self;
	struct {
		char *p;
		size_t len;
		char buf[16];
	} *r = sret;
	long long pts = 0, cpts = -1;
	const char *k = strstr(payload, "\"pts\":");
	if (k)
		pts = atoll(k + 6);
	void *addr = NULL;
	unsigned size = 0;
	if (sscanf(payload, "{\"bufferAddr\":\"%p\",\"bufferSize\":%u", &addr, &size) == 2 && addr && size >= 13 &&
	    !strstr(payload, "\"esData\":2"))
		memcpy(&cpts, (const char *)addr + 5, 8);
	uint32_t sz = 0;
	if (cpts != -1 && size >= 21 && !memcmp((const char *)addr + 13, "SIZE", 4)) {
		uint16_t wh[2];
		memcpy(wh, (const char *)addr + 17, 4);
		sz = (uint32_t)wh[0] << 16 | wh[1];
	}
	const char *es = strstr(payload, "\"esData\":");
	pthread_mutex_lock(&m);
	const char *ans = "Ok";
	const char *acp = getenv("SFSTUB_ACAP_MS");
	if (es && atoi(es + 9) == 2) {
		if (aqn >= 1024 || aq_dur_ns() > (acp ? atoll(acp) : 1000) * 1000000LL) {
			ans = "BufferFull";
		} else if (addr && size) {
			int i = aqn;
			while (i > 0 && aq[i - 1].pts > pts)
				i--;
			memmove(aq + i + 1, aq + i, (aqn - i) * sizeof(*aq));
			aq[i].pts = pts;
			aq[i].frames = a_enc == 1 ? (int)(size / (2 * a_ch)) : (int)ac3_samples(addr, size);
			aq[i].len = (int)size;
			aq[i].s = malloc(size);
			memcpy(aq[i].s, addr, size);
			aqn++;
		}
	} else if (qn + dqn >= cap || dqn >= 4096) {
		ans = "BufferFull";
	} else {
		dq[dqn] = pts;
		dqc[dqn] = cpts;
		dqs[dqn] = sz;
		dqn++;
	}
	pthread_mutex_unlock(&m);
#ifdef SF_STUB_COW
	if (cow_outstanding)
		abort(); /* the previous reply must be destroyed before another Feed */
	r->p = strdup(ans);
	if (!r->p)
		abort();
	cow_outstanding++;
#else
	r->p = r->buf;
	r->len = strlen(ans);
	memcpy(r->buf, ans, r->len + 1);
#endif
}

int _ZN17StarfishMediaAPIs4PlayEv(void *self)
{
	(void)self;
	if (getenv("SFSTUB_WEBOS4"))
		S("Play requested\n");
	pthread_mutex_lock(&m);
	if (!playing && !preroll) {
		clock_starts(now_ns());
	} else if (!playing) {
		want_play = 1; /* the presenter starts the clock once a frame can be shown */
	}
	pthread_mutex_unlock(&m);
	return 1;
}

int _ZN17StarfishMediaAPIs5PauseEv(void *self)
{
	(void)self;
	pthread_mutex_lock(&m);
	if (playing) {
		base_ns = clock_at(now_ns());
		playing = 0;
	}
	want_play = 0;
	pthread_mutex_unlock(&m);
	return 1;
}

static void empty_locked(void)
{
	if (playing)
		base_ns = clock_at(now_ns());
	playing = want_play = 0;
	jump_pending = 1;
	qn = dqn = 0;
	for (int i = 0; i < aqn; i++)
		free(aq[i].s);
	aqn = 0;
}

int _ZN17StarfishMediaAPIs5flushEv(void *self)
{
	(void)self;
	pthread_mutex_lock(&m);
	empty_locked();
	pthread_mutex_unlock(&m);
	S("flush\n");
	return 1;
}

int _ZN17StarfishMediaAPIs4SeekEPKc(void *self, const char *ms)
{
	(void)self;
	const char *e = getenv("SFSTUB_SEEK");
	if (e && !strcmp(e, "0"))
		return 0;
	pthread_mutex_lock(&m);
	empty_locked();
	base_ns = seg_start_ns = atoll(ms) * 1000000LL;
	pthread_mutex_unlock(&m);
	S("Seek %s ms\n", ms);
	return 1;
}

int _ZN17StarfishMediaAPIs15setTimeToDecodeEPKc(void *self, const char *payload)
{
	(void)self;
	const char *e = getenv("SFSTUB_TTD"), *p = strstr(payload, "\"position\":");
	if ((e && !strcmp(e, "0")) || !p)
		return 0;
	pthread_mutex_lock(&m);
	seg_start_ns = atoll(p + 11);
	pthread_mutex_unlock(&m);
	S("setTimeToDecode %s\n", payload);
	return 1;
}

int _ZN17StarfishMediaAPIs6UnloadEv(void *self)
{
	(void)self;
	pthread_mutex_lock(&m);
	running = 0;
	cb_t c = cb;
	void *x = cb_ctx;
	pthread_mutex_unlock(&m);
	pthread_join(th, NULL);
	if (lf)
		fflush(lf);
	if (c)
		c(23, 0, "{\"unloadCompleted\":true}", x);
	return 1;
}

int _ZN17StarfishMediaAPIs7pushEOSEv(void *self) { (void)self; S("pushEOS\n"); return 1; }
int64_t _ZN17StarfishMediaAPIs18getCurrentPlaytimeEv(void *self)
{
	(void)self;
	pthread_mutex_lock(&m);
	int64_t c = clock_at(now_ns());
	pthread_mutex_unlock(&m);
	return c;
}
int _ZN17StarfishMediaAPIs10setHdrInfoEPKc(void *self, const char *p) { (void)self; S("setHdrInfo %s\n", p); return 1; }

/* getMaxVideoResolution(std::string codec, int *w, int *h, int *fps): a 4K decoder for every codec, or what
 * SFSTUB_MAXRES says ("H264=1920x1080@60,VP8=1920x1080@30,*=1920x1088@60": * = any other name, absent = 4K) */
int _ZN3smp4util21getMaxVideoResolutionENSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEPiS7_S7_(void *str, int32_t *w, int32_t *h, int32_t *f)
{
	const char *name = *(const char *const *)str, *t = getenv("SFSTUB_MAXRES");
	*w = 3840, *h = 2160, *f = 60;
	if (!t)
		return 1;
	char key[40];
	for (int pass = 0; pass < 2; pass++) {
		snprintf(key, sizeof(key), "%s=", pass ? "*" : name);
		for (const char *p = t; (p = strstr(p, key)); p++)
			if (p == t || p[-1] == ',') {
				int ww, hh, ff;
				if (sscanf(p + strlen(key), "%dx%d@%d", &ww, &hh, &ff) == 3) {
					*w = ww, *h = hh, *f = ff;
					return 1;
				}
			}
	}
	return 1;
}
