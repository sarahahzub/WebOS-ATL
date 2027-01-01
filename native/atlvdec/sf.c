/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Starfish backend of atlvdec (see sf.h): LG's StarfishMediaAPIs (libplayerAPIs.so.1), reached in C.
 *
 * How the library is called follows the Native App Kit's media/src/starfish_backend.cpp (webos-native-app-kit,
 * GPL-3.0-or-later; which in turn follows PlxNative's src/starfish.c, GPL-3.0-or-later, and Kodi's
 * MediaPipelineWebOS.cpp, GPL-2.0-or-later): the mangled entry points, the object constructed in place in a 64 KiB
 * block (never freed or reused: a late callback carries only its address), the std::string Feed reply through a
 * hidden sret pointer, the BUFFERSTREAM Load payload, the frame-rate envelope, setHdrInfo, getMaxVideoResolution and
 * the Unload -> UnloadCompleted (type 23) -> destructor order. CSWeb (cloudstream-webos-native) plays through that
 * code on the TV. All C++ calls are plain function calls on the ARM EABI (this in r0, sret before it).
 *
 * What is atlvdec's own: ATL is a video-only client whose master clock is the Android app's (ExoPlayer derives its
 * release times from the audio it plays through PulseAudio). The pipeline is loaded without audio and not in
 * low-delay mode, so it presents frames by pts at the declared frame rate (the smooth cadence CSWeb gets); sf.c
 * maps content pts to the pipeline's timeline and keeps the pipeline's clock on the app's due times:
 *   - Play is held until the first due time and issued so that frame lands on it;
 *   - each due time is compared with when the pipeline presents that frame (its clock, from FRAMEREADY events),
 *     and the difference is removed by shifting the pts of AUs not yet fed, a little per AU (never backwards past
 *     the pipeline's clock: late frames stay late on Starfish);
 *   - when the app stops releasing (pause, buffering) the pipeline is paused before it runs ahead of the last
 *     released frame, and the next due time restarts it in step; a seek holds the clock and splices the timeline
 *     (no reload: NDL's reload took ~2 s).
 * Mode B (the app's audio in the same pipeline) has its own seek path: see "Mode B: segments".
 * Env: ATLVDEC_SF_SYNC_MS (default 0) shows frames that much after their due time (display latency trim),
 *      ATLVDEC_SF_LOWDELAY=1 / ATLVDEC_SF_AUDIOSYNC=1 put those flags in the Load payload (default off),
 *      ATLVDEC_SF_DEBUG=1 logs every due time. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ac3.h"
#include "acb.h"
#include "caps.h"
#include "tg_vm.h"
#include "sf.h"
#include "ssguard.h"

void avd_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#define LOG(...) avd_log("starfish: " __VA_ARGS__)
/* atlvdec.c: places the exported ATL window's video (forwarded to xdgshim) */
void *SDL_webOSSetExportedWindow(const char *id, const int *src, const int *dst);

#define OBJ_SIZE 65536
#define SPLICE_GAP_US 40000LL   /* new content after a seek lands this far after the last pts fed */
#define START_US 40000LL        /* the first AU of a load goes to 40 ms on the pipeline's timeline (ATLVDEC_SF_START_MS) */
#define NSAMP 16                /* FRAMEREADY samples kept for the clock estimate (they come ~5 per second) */
#define FEED_LEAD_US 150000LL   /* an AU is never mapped closer than this to the pipeline's clock */
#define DEADBAND_NS 5000000LL   /* sync errors below this are left alone */
#define RESYNC_NS 250000000LL   /* video this far early: hold the clock and restart in step */
#define RING 256
#define LEAD_US 300000LL         /* while playing, AUs are fed at most this far ahead of the clock (ATLVDEC_SF_LEAD_MS); what the
                                  * pipeline holds plays out after a seek: 1 s left the new picture ~1 s late, 300 ms ~0.2 s */
#define POST_SEEK_WAIT_NS 3000000000LL /* after a seek, AUs wait this long at most for the first frame the app shows */
/* Mode B: past POST_SEEK_WAIT, AUs go on waiting while the app still releases decode-only frames (a long GOP: a player
 * seeks from key frames up to ~14 s back, ~4 s of skipping on the TV), until it stops for POST_SEEK_STALL_NS (more than
 * a stream's download pause), at most POST_SEEK_MAX_NS. A frame guessed at instead put the whole segment seconds off
 * its sound (the player shows its buffering spinner meanwhile: waiting costs nothing) */
#define POST_SEEK_STALL_NS 2500000000LL
#define POST_SEEK_MAX_NS 15000000000LL

typedef void (*sf_event_cb)(int type, long long num, const char *str, void *ctx);

/* libstdc++ std::__cxx11::string (pointer, length, 16-byte local buffer): getMaxVideoResolution takes one by
 * value, i.e. by invisible reference on the ARM EABI; the caller owns (and here never destroys) it */
struct cxx_string {
	char *p;
	size_t len;
	union {
		char buf[16];
		size_t cap;
	} u;
};

static struct {
	void *h;
	void (*ctor)(void *self, const char *uid);
	void (*dtor)(void *self);
	int (*load)(void *self, const char *payload, sf_event_cb cb, void *ctx);
	void (*feed)(void *sret, void *self, const char *payload);
	void (*legacy_feed_dtor)(void *str);
	int (*play)(void *self);
	int (*pause)(void *self);
	int (*unload)(void *self);
	int (*push_eos)(void *self);
	void (*notify_fg)(void *self);
	int (*max_res)(struct cxx_string *codec, int32_t *w, int32_t *h, int32_t *fps); /* optional */
	int (*set_hdr)(void *self, const char *payload);                              /* optional */
	int64_t (*playtime)(void *self); /* optional, getCurrentPlaytime: logged next to sf.c's clock (Mode B) */
	int (*flush)(void *self);                      /* optional (every firmware has it): Mode B seeks */
	int (*seek)(void *self, const char *ms);        /* optional: Mode B seeks with ATLVDEC_SF_SEEK=seek */
	int (*ttd)(void *self, const char *payload);    /* optional, setTimeToDecode: after a flush (Kodi) */
} A;
static int api_tried, api_ok;
static char api_why[160], codecs[48];
static struct {
	int known, w, h, fps;
} lim[AVD_CODEC_MAX + 1], none; /* by AVD_CODEC_*; none = the answer for a name no decoder has */

static const char *codec_name(uint32_t c)
{
	if (c == AVD_CODEC_MPEG2) /* ATLVDEC_SF_MPEG2_CODEC: the name the pipeline is given (tests) */
		return getenv("ATLVDEC_SF_MPEG2_CODEC") && *getenv("ATLVDEC_SF_MPEG2_CODEC") ? getenv("ATLVDEC_SF_MPEG2_CODEC") : "MPEG2";
	return c == AVD_CODEC_HEVC ? "H265" : c == AVD_CODEC_VP9 ? "VP9" : c == AVD_CODEC_AV1 ? "AV1" : c == AVD_CODEC_VP8 ? "VP8" : "H264";
}

/* a real decoder: an answer larger than the default the TV gives for any name (1920x1088), or one that differs from
 * what it answers for a name no decoder has (a full-HD-only VP8 decoder says 1920x1080) */
static int listed(uint32_t c)
{
	if (c > AVD_CODEC_MAX || !lim[c].known)
		return 0;
	if ((long long)lim[c].w * lim[c].h > 1920LL * 1088)
		return 1;
	if (!none.known)
		return lim[c].w > 0 && lim[c].h > 0;
	return lim[c].w != none.w || lim[c].h != none.h || lim[c].fps != none.fps;
}

static int ask_max(const char *name, int *known, int *w, int *h, int *fps)
{
	struct cxx_string s;
	memset(&s, 0, sizeof(s));
	s.p = s.u.buf;
	s.len = strlen(name);
	memcpy(s.u.buf, name, s.len + 1);
	int32_t ww = 0, hh = 0, f = 0;
	*known = (A.max_res(&s, &ww, &hh, &f) & 0xFF) != 0;
	*w = ww, *h = hh, *fps = f;
	return *known;
}

int sf_available(int acb, char *why, size_t n)
{
	if (!api_tried) {
		api_tried = 1;
#ifdef SF_STUB
		void *h = dlopen(NULL, RTLD_NOW);
#else
		void *h = dlopen("libplayerAPIs.so.1", RTLD_NOW | RTLD_GLOBAL);
#endif
		if (!h) {
			snprintf(api_why, sizeof(api_why), "dlopen libplayerAPIs.so.1: %s", dlerror());
			goto out;
		}
#define R(p, s)                                                     \
	if (!(*(void **)&A.p = dlsym(h, s))) {                          \
		snprintf(api_why, sizeof(api_why), "missing %s", s);        \
		goto out;                                                   \
	}
		R(ctor, "_ZN17StarfishMediaAPIsC1EPKc");
		R(dtor, "_ZN17StarfishMediaAPIsD1Ev");
		R(load, "_ZN17StarfishMediaAPIs4LoadEPKcPFvixS1_PvES2_");
		/* Feed's return ABI changed from the pre-C++11 COW string to the
		 * C++11 string. webOS 3.9.3 exports the former name. Both use a
		 * hidden return slot, beginning with a data pointer. The COW
		 * reply must be copied before its own libstdc++ destructor. */
		*(void **)&A.feed = dlsym(h, "_ZN17StarfishMediaAPIs4FeedB5cxx11EPKc");
		if (!A.feed) {
			R(feed, "_ZN17StarfishMediaAPIs4FeedEPKc");
			R(legacy_feed_dtor, "_ZNSsD1Ev");
			LOG("legacy Starfish Feed string ABI");
		}
		R(play, "_ZN17StarfishMediaAPIs4PlayEv");
		R(pause, "_ZN17StarfishMediaAPIs5PauseEv");
		R(unload, "_ZN17StarfishMediaAPIs6UnloadEv");
		R(push_eos, "_ZN17StarfishMediaAPIs7pushEOSEv");
		R(notify_fg, "_ZN17StarfishMediaAPIs16notifyForegroundEv");
#undef R
		*(void **)&A.max_res = dlsym(h, "_ZN3smp4util21getMaxVideoResolutionENSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEPiS7_S7_");
		if (!A.max_res)
			*(void **)&A.max_res = dlsym(h, "_ZN3smp4util21getMaxVideoResolutionERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEPiS8_S8_");
		*(void **)&A.set_hdr = dlsym(h, "_ZN17StarfishMediaAPIs10setHdrInfoEPKc");
		*(void **)&A.playtime = dlsym(h, "_ZN17StarfishMediaAPIs18getCurrentPlaytimeEv");
		*(void **)&A.flush = dlsym(h, "_ZN17StarfishMediaAPIs5flushEv");
		*(void **)&A.seek = dlsym(h, "_ZN17StarfishMediaAPIs4SeekEPKc");
		*(void **)&A.ttd = dlsym(h, "_ZN17StarfishMediaAPIs15setTimeToDecodeEPKc");
		A.h = h;
		api_ok = 1;
		strcpy(codecs, "h264 hevc");
		if (A.max_res) {
			ask_max("ATLNONE", &none.known, &none.w, &none.h, &none.fps);
			LOG("decoder for no codec: %s %dx%d@%d", none.known ? "reported" : "not reported", none.w, none.h, none.fps);
		}
		for (uint32_t c = AVD_CODEC_H264; c <= AVD_CODEC_MAX; c++) {
			if (!A.max_res || c == AVD_CODEC_MPEG2)
				continue;
			ask_max(codec_name(c), &lim[c].known, &lim[c].w, &lim[c].h, &lim[c].fps);
			LOG("decoder %s: %s %dx%d@%d%s", codec_name(c), lim[c].known ? "reported" : "not reported", lim[c].w, lim[c].h,
			    lim[c].fps, listed(c) ? "" : " (not a decoder of its own)");
		}
		if (listed(AVD_CODEC_VP9))
			strcat(codecs, " vp9");
		if (listed(AVD_CODEC_AV1))
			strcat(codecs, " av1");
		if (listed(AVD_CODEC_VP8))
			strcat(codecs, " vp8");
		/* MPEG-2: LG's buffer-stream pipeline takes the name "MPEG2" (other names: Resource Allocation Error) but
		 * acquires no decoder for it and answers every Feed with "Error" (webOS 10.3 and 11.2, 720x480 test stream
		 * and HDHomeRun's channels), so the picture stayed black. Not offered: ATL decodes MPEG-2 with FFmpeg.
		 * ATLVDEC_SF_MPEG2=1 offers it again (tests). */
		if (getenv("ATLVDEC_SF_MPEG2") && !strcmp(getenv("ATLVDEC_SF_MPEG2"), "1"))
			strcat(codecs, " mpeg2");
		LOG("libplayerAPIs ready (%s; setHdrInfo %s)", codecs, A.set_hdr ? "yes" : "no");
	}
out:
	if (!api_ok) {
		if (why)
			snprintf(why, n, "%s", api_why);
		return -1;
	}
	return acb ? acb_probe(A.h, why, n) : 0;
}

const char *sf_codecs(void)
{
	return api_ok ? codecs : "";
}

int sf_limit(uint32_t c, int *w, int *h, int *fps)
{
	if (!sf_codec_ok(c) || c == AVD_CODEC_MPEG2)
		return 0;
	int known = c <= AVD_CODEC_MAX && lim[c].known && lim[c].w > 0;
	*w = known ? lim[c].w : 1920, *h = known ? lim[c].h : 1080, *fps = known && lim[c].fps > 0 ? lim[c].fps : 60;
	return 1;
}

int sf_has_hdr(void)
{
	return api_ok && A.set_hdr != NULL;
}

int sf_codec_ok(uint32_t c)
{
	return api_ok && (c == AVD_CODEC_H264 || c == AVD_CODEC_HEVC ||
	                  (c == AVD_CODEC_MPEG2 && getenv("ATLVDEC_SF_MPEG2") && !strcmp(getenv("ATLVDEC_SF_MPEG2"), "1")) ||
	                  ((c == AVD_CODEC_VP9 || c == AVD_CODEC_AV1 || c == AVD_CODEC_VP8) && listed(c)));
}

static int64_t mono_ns(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000000LL + t.tv_nsec;
}

static int env_on(const char *n)
{
	const char *v = getenv(n);
	return v && !strcmp(v, "1");
}

/* ---------------------------------------------------------------------------------------------- events (any thread) */

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static unsigned ev_epoch;                  /* events with another epoch are dropped */
static int ev_load_completed, ev_unload_completed, ev_first_frame, ev_eos;
static int64_t fr_out_us[NSAMP], fr_at_ns[NSAMP]; /* recent FRAMEREADY: presented pts (pipeline timeline) and when */
static int fr_n, fr_i;
static int64_t fr_valid_after_ns;          /* samples older than the last Play/Pause are ignored */
static int64_t fr_first_out_us, fr_first_at_ns; /* the first sample since then (fr_n > 0) */
static int64_t fr_last_out_us;             /* the last one reported, whenever that was */
static long long ev_displayed, ev_dropped, ev_frameready;
static long long ev_displayed_all, ev_dropped_all; /* since the Load (stats() resets the others) */

/* The callback owns its strings only until it returns. Keep at most the
 * current format of each track and call ACB on the main thread, outside mu. */
static int use_acb, acb_play_pending;
static int ev_error;                       /* the pipeline reported an error (trial_tick) */
static int64_t offered_ns;                 /* when the first AU was offered to it */
static unsigned offered, taken;            /* AUs offered to it, and taken */
static char *ev_video, *ev_audio;

static void on_event(int type, long long num, const char *str, void *ctx)
{
	unsigned e = (unsigned)(uintptr_t)ctx;
	int64_t now = mono_ns();
	pthread_mutex_lock(&mu);
	if (e != ev_epoch) {
		pthread_mutex_unlock(&mu);
		return;
	}
	if (type == 0) { /* FRAMEREADY: num = presented pts in ns */
		ev_frameready++;
		fr_last_out_us = num / 1000;
		if (now > fr_valid_after_ns) {
			if (!fr_n)
				fr_first_out_us = num / 1000, fr_first_at_ns = now;
			fr_out_us[fr_i] = num / 1000;
			fr_at_ns[fr_i] = now;
			fr_i = (fr_i + 1) % NSAMP;
			if (fr_n < NSAMP)
				fr_n++;
		}
		int first = !ev_first_frame;
		ev_first_frame = 1;
		pthread_mutex_unlock(&mu);
		if (first)
			LOG("first frame presented (pts %.3f s)", num / 1e9);
		return;
	}
	if (type == 48 || type == 49) { /* the sink's dropped / displayed frames per poll (webOS 5+ numbering) */
		if (type == 48)
			ev_dropped += num, ev_dropped_all += num;
		else
			ev_displayed += num, ev_displayed_all += num;
		pthread_mutex_unlock(&mu);
		return;
	}
	if (type == 23) {
		ev_unload_completed = 1;
		pthread_cond_broadcast(&cv);
	}
	const char *s = str ? str : "";
	if (use_acb && (type == 0x04 || type == 0x07) && *s) {
		char **info = type == 0x04 ? &ev_video : &ev_audio;
		free(*info);
		*info = strdup(s);
	}
	if ((use_acb && type == 0x16) || strstr(s, "loadCompleted") || strstr(s, "\"loaded\""))
		ev_load_completed = 1;
	if (strstr(s, "endOfStream"))
		ev_eos = 1;
	int refused = type == 18 && !ev_first_frame;
	if (type == 18 || type == 19)
		ev_error = 1;
	pthread_mutex_unlock(&mu);
	/* some events (e.g. 44 on webOS 10, about every 0.5-5 s) carry a binary struct, not text: don't log the bytes */
	int text = *s == '{' || *s == '[';  /* JSON may hold UTF-8 */
	if (!text) {
		const unsigned char *p = (const unsigned char *)s;
		while (*p && (p - (const unsigned char *)s) < 300 && ((*p >= 0x20 && *p < 0x7f) || *p == '\n' || *p == '\t'))
			p++;
		text = !*p || (p - (const unsigned char *)s) >= 300;
	}
	LOG("event type=%d num=%lld %.300s%s", type, num, text ? s : "(binary)", refused ? " (pipeline refused the stream)" : "");
}

/* ------------------------------------------------------------------------------------------- state (main thread) */

static void *obj;
static int loaded;
static unsigned epoch;
static struct avd_open cur;
static char wid[128];
static int area[4] = {0, 0, 1920, 1080};
static uint32_t src_w, src_h; /* the size of the frames on the screen: cur's, or the one before while a resize is under way */
static struct {
	uint32_t w, h;
	int fps;
} lim_load; /* what the Load declared the stream may become (adaptiveStreaming); w 0: its size stays */

/* Another size on the loaded pipeline. A player whose decoder was configured for one quality only closes it and opens
 * one of the new size when the quality changes, while its audio track plays on. The pipeline went away with the old
 * decoder and took the sound along: the track moved to ALSA for the rest of the video, and the picture came back up to
 * 3 s behind it. The Load declares adaptiveResolution, so the decoder takes the new size in mid-stream. A pipeline that
 * shows no frame of it within RESIZE_WAIT_NS of playing is given up: atlvdec starts a fresh one with the AUs kept here
 * (sf_resize_failed) and this TV is not asked again (learnt.resize). ATLVDEC_SF_RESIZE=0 turns it off. */
#define RESIZE_WAIT_NS 2500000000LL
#define KEEP_MAX_BYTES (24u << 20)
#define KEEP_MAX_N 500 /* they and the AUs queued behind them fit atlvdec's queue */
static struct {
	int on;           /* no frame of the new size was presented yet */
	int failed;
	int64_t from_out; /* timeline us of its first shown frame (INT64_MIN: not placed yet) */
	int64_t ran_ns, last_ns; /* how long the clock ran past that with frames to show */
} rsz;
static struct {
	struct kept {
		uint8_t *p;
		uint32_t len;
		int64_t pts;
	} *au;
	int n, cap, over;
	size_t bytes;
} kept;
static void resize_placed(int64_t out);
static void kept_clear(void);

static int playing, replayed;
static int hidden; /* tv32: the app's SurfaceView is not shown: no region until it is */

static int64_t play_at_ns;   /* scheduled Play (0: none) */
static int64_t hold_k_us;    /* the pipeline's clock (timeline us) while it is held */
static int64_t c_guess_ns;   /* when timeline 0 is presented, until FRAMEREADY says */

static int have_shift, splice_pending, realign;
static int64_t hold_at_us; /* after a seek: hold the clock when it reaches this (where the new content starts) */
static int64_t shift_us, max_out_us, fed_max_out_us;
/* after a seek: the AUs wait (in atlvdec's queue) until the app shows its first frame. Players decode from the key
 * frame before the seek target and show nothing before the target (released with render=false); those AUs went on
 * the pipeline's timeline like shown ones, a GOP of up to 5 s that the pipeline then played out after the seek, so
 * the new content came seconds late and caught up over the next 10-20 s with dropped frames. Now they are fed
 * behind the clock (decoded, never shown) and the first shown frame is placed on its due time. */
static int post_seek;
static int64_t post_seek_ns, seek_first_pts = INT64_MIN;
static unsigned long seek_dropped;
static int64_t corr_left_us, corr_step_us, corr_until_pts; /* pending timeline correction, applied per AU */
static int corr_fast; /* Mode B: a guessed segment start being put right: at 2x (or 2/3) all the way */
/* clock drift between the app (its audio) and the pipeline: corrections per second, fed in continuously */
static double drift;               /* timeline us per content us */
static int64_t drift_t0_ns, drift_sum_us;
/* the latest pts fed since the start or the last flush. Players feed in decode order: an anchor frame, then the
 * B-frames before it (lower pts). Timeline changes (corrections, drift, the clock floor) are made only on a frame past
 * it, so every frame between two anchors gets the same shift and display order stays as the pts say. They changed per
 * AU: in streams with B-pyramids over 17 frames (decode order 0, 16, 8, 4, 2, 1 ...) the B-frames fed after
 * an anchor got up to 16 correction steps more than it, landed after it on the timeline, the pipeline's frame rate
 * read 15 / 60 / 6609 fps and the picture fell 1-3 s behind the sound every 10 s (sftest SFTEST_GOP=17). */
static int64_t head_pts, head_out;
/* the lead check for an AU that jumps the timeline ahead (an anchor before its B-frames): those come after it in
 * decode order but are due before it, from the previous anchor on, so it is fed by their times (gate_us), not its
 * own. Fed by its own, it waited in atlvdec's queue with the B-frames behind it until 0.3 s before itself, and half of
 * them reached the pipeline late (sftest SFTEST_GOP=17: 8 of every 17 dropped). */
static int64_t gate_pts = INT64_MIN, gate_us;
static unsigned drift_n;
static int64_t frame_us, last_due_pts;
static struct {
	int64_t pts, out;
} ring[RING];
static int ring_n, ring_i;

static int64_t rel_pts, rel_out, rel_ns; /* the last frame the app released */
/* video late by more than LATE_RESYNC_NS (the pipeline fell behind the app's clock, e.g. while the TV was short of
 * memory): the pipeline shows frames at the stream's frame rate and the corrections cannot pull the timeline in past
 * its clock, so the picture stayed seconds behind the sound for the rest of the film (13 s after a minute of memory
 * pressure). It now catches up like after a seek: the frames still queued are decoded behind the clock (not shown)
 * and the next frame the app shows goes on its due time. At most every LATE_RESYNC_GAP_NS; ATLVDEC_SF_CATCHUP=0
 * turns it off. */
#define LATE_RESYNC_NS 1000000000LL
#define LATE_RESYNC_GAP_NS 10000000000LL
static int64_t last_catchup_ns;
static int catchup_on(void)
{
	const char *e = getenv("ATLVDEC_SF_CATCHUP");
	return !(e && !strcmp(e, "0"));
}
static unsigned long feeds_total;

/* Mode B (proto.h): the app's audio track feeds this pipeline (esData 2) and its position is this pipeline's clock.
 * The clock is then the audio's: sf.c never holds it to line up video (that would stop the sound); video is moved on
 * the timeline instead, and only the track's play()/pause() start and stop the clock. */
#define PAIR_MS 2500            /* after a Mode B OPEN, how long the Load waits at most for the audio track (ATLVDEC_SF_PAIR_MS) */
#define ALEAD_US 250000LL       /* audio fed at most this far ahead of the clock (ATLVDEC_SF_ALEAD_MS) */
#define ACHUNK_US 40000LL       /* audio goes to the pipeline in pieces of at most this */
#define AQ_MAX_BYTES (4u << 20)
/* the app's audio ran out (it writes slower than real time: a TV short of memory, 2 s GCs): on Android the track's
 * position then waits for the audio, and the app's video with it. ATL's position did (atl_avb.c), but this pipeline's
 * clock ran on, so the audio that came next was already behind it (an ExoPlayer app after a long seek: fed up to 2.3 s late,
 * choppy sound and the picture no longer in step). The pipeline is now paused when its clock reaches the end of the
 * audio fed, and plays again once UNDERRUN_MS of audio waits ahead of it (ATLVDEC_SF_UNDERRUN_MS; 0 turns it off). */
#define UNDERRUN_US 200000LL
#define UNDERRUN_EARLY_US 20000LL /* paused this much before the end of the fed audio (the tick and Pause take time) */
static int a_starved;
static int pair_wait, mode_b, a_attached, a_playing, a_rate, a_ch;
/* the track's encoding (proto.h AOPEN): 1 PCM 16-bit; 5 AC-3 and 6 E-AC-3 go to the pipeline as they are, LG's
 * decoder plays them (and passes them on to a sound bar as the TV's sound settings say), as Chromium's webOS
 * launcher and Kodi's webOS player send them ("AC3", "AC3 PLUS" + ac3PlusInfo) */
static int a_enc = 1;
static int64_t pair_deadline_ns, pw_due, pw_pts = INT64_MIN; /* the first frame shown while the Load waited */
static int64_t pw_dec_max = INT64_MIN; /* and the decode-only ones released before it */
static unsigned long pw_dec_n;
/* The app shows frames one after another while the Load waits: its clock runs without a track, so the video has no
 * sound (ExoPlayer shows one frame until its audio plays) and the Load waits no longer. After the whole wait the
 * picture was 2.5 s behind the app's clock and lost frames for 20 s to come back to it. */
#define SILENT_NS 300000000LL
#define SILENT_GAP_NS 200000000LL /* a longer gap: paused, or another first frame */
static int64_t pw_last_due, pw_run_ns;
static unsigned a_gen;
static int64_t a_base_out = -1; /* timeline us of this generation's first frame (-1: not placed yet) */
static int64_t a_frames, a_fed_frames, a_fed_end_out;
struct achunk {
	uint8_t *p;
	uint32_t len, off;
	int64_t frame0; /* this generation's frame number of p[0] */
	uint32_t samples; /* AC-3 / E-AC-3: the samples it holds (it goes to the pipeline whole) */
	unsigned gen;
};
static struct achunk *aq;
static int aq_n, aq_cap;
static size_t aq_bytes;
static int a_gen_played; /* this generation's sound was placed and the clock was started with it */
/* the sound in the pipeline that its clock has not passed yet: a flush takes it out, the app's track does not know and
 * writes no more until it was played. A resized stream whose sound goes on feeds it again (a_refeed) */
static struct aheld {
	uint8_t *p;
	uint32_t len;
	int64_t out, end;
} *ah;
static int ah_n, ah_cap;
/* Mode B segments: the Load opens one and so does each seek (see "Mode B: segments") */
#define ALIGN_N 16
#define ALIGN_AFTER_NS 1000000000LL
#define ALIGN_MAX_US 500000LL /* 100 ms until 0.2.205: the app's clock was off for its first 10 s (atl_avb.c, fixed) */
/* ExoPlayer eases its clock onto the track's position at 10 % (media3 1.6 and later): its due times start up to 200 ms
 * off and come to the picture by themselves within 3 s. Measured in that time, the picture was moved off the sound by
 * what was about to go away. Two medians this far apart must agree first, or ALIGN_SETTLE_MAX_NS be over */
#define ALIGN_SETTLE_NS 500000000LL
#define ALIGN_SETTLED_NS 15000000LL
#define ALIGN_SETTLE_MAX_NS 8000000000LL
#define ALIGN_LATE_NS 11000000000LL /* checked once more then: ExoPlayer has taken a new audio timestamp (every 10 s) */
/* a check moves nothing if the clock estimate moved more than this since the app's clock last started running (the
 * segment went live, or a Play after a pause) less than ALIGN_FRESH_NS ago: the app (ExoPlayer) took its audio
 * timestamp then and keeps it 10 s, so its due times are that far off the clock, not the picture; moving onto them put
 * the picture off the sound until the check 11 s on moved it back. The check is made again 11 s after that start */
#define ALIGN_DRIFT_NS 20000000LL
#define ALIGN_FRESH_NS 10000000000LL
#define ALIGN_GUESS_MAX_US 10000000LL /* a segment whose start was guessed (no frame shown in time): any offset, and */
#define ALIGN_GUESS_TIMES 3            /* measured again after each move, up to this many */
static struct {
	int n;                   /* 0: the Load's */
	int kind;                /* SEG_LOAD, SEG_SEEK (flush / Seek) or SEG_SPLICE */
	int64_t base;            /* timeline us of its first shown frame and of its sound (-1: not placed yet) */
	int64_t play_hold, allow; /* the clock at its first Play; the time given to the decoder before base */
	int64_t dec_lo, dec_hi;  /* where its decode-only frames go: behind the clock */
	int64_t key_pts;         /* content pts of its first AU */
	int64_t dec_max;         /* the largest pts the app released as decode-only before the first shown frame */
	int64_t anchor_pts;      /* the first frame the app shows (INT64_MIN: not known yet) */
	int64_t open_ns, play_ns, live_ns;
	int audio_free;          /* the next audio track's sound starts at base */
	int live;                /* a frame was presented since its first Play: the app's clock runs */
	int replayed, reported;
	unsigned long dec_released, dec_fed, dec_skipped;
	int64_t dec_last_ns;     /* when the app last released a decode-only frame (0: not yet) */
	int guessed, aligned;    /* its start was not a frame the app showed; the alignments made */
	int late;                /* the check at ALIGN_LATE: 1 under way, 2 done */
	int64_t z_ref, z_ref_ns; /* the clock estimate (clock_c_ns) when the app's clock last started running, and when */
	int64_t late_from_ns;    /* the check at ALIGN_LATE counts from here (live_ns, or a later start of the app's clock) */
	long long drop0, disp0;  /* the sink's counters when it opened */
	int64_t err[ALIGN_N];    /* due time errors from ALIGN_AFTER after it went live: one alignment */
	int err_n;
	int64_t set_med, set_ns; /* their last median and when it was taken (0: none): moved onto only once they stand still */
} seg;
/* where the video was on the sound's timeline in the last segment that had both: a resized stream goes on there */
static struct {
	int valid;
	unsigned gen;
	int64_t a_base, shift;
} cont;
static struct avd_aclock *ack;
static struct {
	unsigned long feeds, full, late, errors, dropped, starved;
	int64_t lead_min, lead_max, starved_us;
} ast;
static int64_t err_f_ns;
static int err_n;
/* a segment without a track (lone_due): its frames count from here, the last one released and its place, it runs alone */
static int64_t lone_from_ns, lone_last_ns, lone_out;
static int lone_ran;

static struct {
	unsigned long dues, timed, corrections, holds, resyncs, feeds, full, errors, lead;
	int64_t err_abs_sum, err_max;
	int64_t last_ns;
} st;

static int64_t clock_c_ns(void)
{
	int64_t c = c_guess_ns;
	pthread_mutex_lock(&mu);
	for (int i = 0; i < fr_n; i++) {
		int64_t ci = fr_at_ns[i] - fr_out_us[i] * 1000; /* callbacks come after the frame: the smallest is closest */
		if (i == 0 || ci < c)
			c = ci;
	}
	pthread_mutex_unlock(&mu);
	return c;
}

static int clock_samples(void)
{
	pthread_mutex_lock(&mu);
	int n = fr_n;
	pthread_mutex_unlock(&mu);
	return n;
}

static int64_t pos_out_us(int64_t now)
{
	return playing ? (now - clock_c_ns()) / 1000 : hold_k_us;
}

static void samples_reset(int64_t now)
{
	pthread_mutex_lock(&mu);
	fr_n = fr_i = 0;
	fr_valid_after_ns = now + 30000000LL; /* a callback for a frame presented before the Play/Pause */
	pthread_mutex_unlock(&mu);
}

static void aclock_publish(void);
static void do_play(int64_t now, const char *why)
{
	play_at_ns = 0;
	/* webOS 4 rejects Play during preroll. Keep feeding until the load
	 * event attaches the sink, then start the clock with the actual Play. */
	if (use_acb && !acb_loaded()) {
		acb_play_pending = 1;
		return;
	}
	acb_play_pending = 0;
	int rc = A.play(obj);
	if (use_acb) {
		if (!(rc & 0xFF)) {
			LOG("Play refused after ACB sink attachment");
			return;
		}
		acb_playing();
	}
	playing = 1;
	ssguard_state(1);
	c_guess_ns = now - hold_k_us * 1000;
	samples_reset(now);
	if (mode_b && !seg.live) {
		seg.play_ns = now; /* the app's clock waits for the first frame presented (sf_tick) */
		seg.play_hold = hold_k_us;
		seg.replayed = 0;
	} else if (mode_b) { /* a Play after a pause: the app's clock runs again from here, its audio timestamp taken now */
		seg.z_ref = clock_c_ns();
		seg.z_ref_ns = seg.late_from_ns = now;
		/* the app's clock eases onto the track's position again: a check under way starts over */
		if (seg.late == 1)
			seg.late = 0, seg.err_n = ALIGN_N;
		else if (seg.err_n < ALIGN_N)
			seg.err_n = 0, seg.set_ns = 0;
	}
	if (mode_b && a_base_out >= 0)
		a_gen_played = 1;
	LOG("Play -> %d (%s, clock at %.3f s)", rc & 0xFF, why, hold_k_us / 1e6);
	aclock_publish();
}

static void do_pause(int64_t now, const char *why)
{
	play_at_ns = 0;
	acb_play_pending = 0;
	if (!playing)
		return;
	if (!mode_b || seg.live) { /* Mode B before a frame was presented: the pipeline has not started, the clock stays */
		int64_t from = hold_k_us;
		hold_k_us = pos_out_us(now);
		/* no frame reported since the Play: the clock is a guess, and the pipeline may still wait for a frame (up to
		 * 1 s ahead was seen, and the next video that far off). Its own position then, where it is between the two */
		if (mode_b && A.playtime && !clock_samples()) {
			int64_t pt = A.playtime(obj) / 1000;
			if (pt >= from && pt < hold_k_us)
				hold_k_us = pt;
		}
	}
	int rc = A.pause(obj);
	playing = 0;
	ssguard_state(0);
	samples_reset(now);
	st.holds++;
	LOG("Pause -> %d (%s, clock held at %.3f s)", rc & 0xFF, why, hold_k_us / 1e6);
	aclock_publish();
}

static int64_t ring_find(int64_t pts)
{
	for (int k = 0, i = ring_i; k < ring_n; k++) {
		i = (i + RING - 1) % RING;
		if (ring[i].pts == pts)
			return ring[i].out;
	}
	return INT64_MIN;
}

static void ring_put(int64_t pts, int64_t out)
{
	ring[ring_i].pts = pts;
	ring[ring_i].out = out;
	ring_i = (ring_i + 1) % RING;
	if (ring_n < RING)
		ring_n++;
}

/* a shown frame's place on the timeline: pts + shift_us, with pending corrections (and Mode A's drift) taken in on
 * anchors only (see head_pts); floor (Mode A, playing): never at or behind the pipeline's clock */
static int64_t on_timeline(int64_t pts, int floor)
{
	int head = head_pts == INT64_MIN || pts > head_pts;
	int64_t prev_head = head_pts;
	if (corr_left_us && head) {
		/* faster while far off (after a seek or a late start): frames then come quicker than real time briefly */
		int64_t step = corr_left_us > 100000 || corr_left_us < -100000 ? corr_step_us * 3 : corr_step_us;
		if (mode_b && (corr_left_us > 1000000 || corr_left_us < -1000000 || (corr_fast && (corr_left_us > 40000 || corr_left_us < -40000)))) {
			/* seconds off (a guessed segment start): the picture runs at 2x (or 2/3) until it is there. Steps are
			 * taken on anchors only (B-frames sit between them): half the content since the last one */
			int64_t gap = prev_head != INT64_MIN && pts > prev_head && pts - prev_head < 1000000 ? pts - prev_head : frame_us;
			if (gap / 2 > step)
				step = gap / 2;
		}
		int64_t s = corr_left_us > step ? step : corr_left_us < -step ? -step : corr_left_us;
		shift_us += s;
		corr_left_us -= s;
		if (!corr_left_us) {
			corr_until_pts = pts; /* frames from here on show the whole correction */
			corr_fast = 0;
		}
	}
	if (head && drift != 0 && head_pts != INT64_MIN && pts - head_pts < 1000000)
		shift_us += (int64_t)(drift * (pts - head_pts));
	if (head)
		head_pts = pts;
	int64_t out = pts + shift_us;
	if (floor && playing && head) { /* the frame would be dropped: give up the rest of the correction.
		 * A B-frame behind it stays where it is and is dropped: moving the timeline for it put it after its anchor */
		int64_t min_out = pos_out_us(mono_ns()) + FEED_LEAD_US;
		if (out < min_out) {
			shift_us += min_out - out;
			out = min_out;
			corr_left_us = 0;
			corr_fast = 0;
			corr_until_pts = pts;
		}
	}
	if (out < 0)
		out = 0;
	if (head) {
		int64_t f = frame_us > 0 ? frame_us : 40000;
		gate_pts = pts;
		gate_us = prev_head != INT64_MIN && head_out != INT64_MIN && pts - prev_head > f * 3 / 2 && head_out + f < out
			? head_out + f : out;
		head_out = out;
	}
	if (out > max_out_us)
		max_out_us = out;
	ring_put(pts, out);
	return out;
}

/* Mode A */
static int64_t map_pts(int64_t pts)
{
	int64_t out = ring_find(pts); /* a retried AU (BufferFull) keeps its place */
	if (out != INT64_MIN)
		return out;
	if (seek_first_pts != INT64_MIN && pts < seek_first_pts) {
		/* before the first frame shown after the seek: decoded (later frames need it), behind the clock (not shown) */
		int64_t late = (playing ? pos_out_us(mono_ns()) : hold_k_us) - 1000000;
		out = late > 0 ? late : 0;
		ring_put(pts, out);
		return out;
	}
	if (!have_shift) {
		have_shift = 1;
		const char *st0 = getenv("ATLVDEC_SF_START_MS");
		shift_us = (st0 && *st0 ? atoll(st0) * 1000 : START_US) - pts;
	} else if (splice_pending) {
		/* after the last AU fed (the pipeline keeps what it has: no flush) and never closer than FEED_LEAD to its clock */
		splice_pending = 0;
		int64_t floor_us = playing ? pos_out_us(mono_ns()) + FEED_LEAD_US : hold_k_us;
		int64_t base = (fed_max_out_us > floor_us ? fed_max_out_us : floor_us) + SPLICE_GAP_US;
		shift_us = base - pts;
		resize_placed(base);
		if (playing)
			hold_at_us = base - SPLICE_GAP_US / 2; /* what was fed before plays out, then the clock waits for the app */
		LOG("splice: pts %.3f s -> %.3f s", pts / 1e6, base / 1e6);
	}
	return on_timeline(pts, 1);
}

static void state_reset(void)
{
	playing = replayed = realign = acb_play_pending = 0;
	ssguard_state(0);
	hold_at_us = 0;
	play_at_ns = hold_k_us = c_guess_ns = 0;
	a_starved = 0;
	have_shift = splice_pending = 0;
	shift_us = max_out_us = fed_max_out_us = 0;
	post_seek = 0;
	seek_first_pts = INT64_MIN;
	corr_left_us = corr_until_pts = 0;
	corr_fast = 0;
	corr_step_us = 2000;
	drift = 0;
	drift_t0_ns = drift_sum_us = 0;
	head_pts = head_out = INT64_MIN;
	drift_n = 0;
	last_due_pts = INT64_MIN;
	ring_n = ring_i = 0;
	rel_pts = rel_out = rel_ns = 0;
	err_f_ns = 0;
	err_n = 0;
	feeds_total = 0;
	memset(&seg, 0, sizeof(seg));
	seg.base = -1;
	cont.valid = 0;
	memset(&rsz, 0, sizeof(rsz));
	kept_clear();
	a_gen_played = 0;
	memset(&st, 0, sizeof(st));
	st.last_ns = mono_ns();
}

/* ------------------------------------------------------------------------------------------------------- payloads */

static void json_str(char *o, size_t n, const char *s)
{
	size_t k = 0;
	for (; *s && k + 2 < n; s++) {
		if (*s == '"' || *s == '\\')
			o[k++] = '\\';
		if ((unsigned char)*s >= 0x20)
			o[k++] = *s;
	}
	o[k] = 0;
}

static int rate_class(double fps)
{
	static const int c[] = {24, 25, 30, 50, 60};
	for (int i = 0; i < 5; i++)
		if (fps <= c[i] + 0.01)
			return c[i];
	return (int)(fps + 0.999);
}

static void rate_fraction(uint32_t milli, long long *num, long long *den)
{
	static const struct {
		uint32_t milli;
		long long num, den;
	} k[] = {{23976, 24000, 1001}, {29970, 30000, 1001}, {59940, 60000, 1001}, {119880, 120000, 1001}};
	for (unsigned i = 0; i < sizeof(k) / sizeof(k[0]); i++)
		if (milli + 5 >= k[i].milli && milli <= k[i].milli + 5) {
			*num = k[i].num, *den = k[i].den;
			return;
		}
	if (milli % 1000 == 0) {
		*num = milli / 1000, *den = 1;
		return;
	}
	*num = milli, *den = 1000;
}

/* audio: Mode B, the app's PCM comes along (esData 2); the pipeline then runs on the audio's clock (audioSync) */
static void build_load(char *p, size_t n, const struct avd_open *o, int audio)
{
	char app[160], win[160];
	json_str(app, sizeof(app), getenv("APPID") ? getenv("APPID") : "");
	json_str(win, sizeof(win), wid);
	/* webOS 10.3.1 refuses H.264 declared as 4K: an H.264 stream of unknown size (an app that gave none) is declared
	 * full HD, like most H.264 is */
	int fhd = o->codec == AVD_CODEC_MPEG2 ||
	          (o->codec == AVD_CODEC_H264 && (!o->width || !o->height || (o->width <= 1920 && o->height <= 1088)));
	int mw = fhd ? 1920 : 3840, mh = fhd ? 1080 : 2160;
	if (listed(o->codec)) {
		if (lim[o->codec].w < mw)
			mw = lim[o->codec].w;
		if (lim[o->codec].h < mh)
			mh = lim[o->codec].h;
	}
	double fps = o->fps_milli / 1000.0;
	int mfps = o->codec == AVD_CODEC_H264 && fps > 0 ? rate_class(fps) : 60;
	/* Mode B: the Load's decode-only frames go to 0, below ptsToDecode, where the pipeline decodes and does not show
	 * them (Kodi and Nuvio Load with the start position there; ATLVDEC_SF_PTD=0: 0) */
	char es[160];
	snprintf(es, sizeof(es), "{\"pauseAtDecodeTime\":%s,\"ptsToDecode\":%d,\"seperatedPTS\":true",
	         use_acb ? "true" : "false", audio && !(getenv("ATLVDEC_SF_PTD") && !strcmp(getenv("ATLVDEC_SF_PTD"), "0")) ? 1000000 : 0);
	if (o->fps_milli) {
		long long num, den;
		rate_fraction(o->fps_milli, &num, &den);
		snprintf(es + strlen(es), sizeof(es) - strlen(es), ",\"videoFpsValue\":%lld,\"videoFpsScale\":%lld", num, den);
	}
	strcat(es, "}");
	char pcm[200] = "";
	if (audio && a_enc == 6)
		snprintf(pcm, sizeof(pcm), ",\"ac3PlusInfo\":{\"channels\":%d,\"frequency\":%.1f}", a_ch, a_rate / 1000.0);
	else if (audio && a_enc == 1) /* ss4s's pcmInfo (moonlight-tv feeds PCM to this pipeline the same way) */
		snprintf(pcm, sizeof(pcm), ",\"pcmInfo\":{\"channelMode\":\"%s\",\"format\":\"S16LE\",\"sampleRate\":%g,"
		         "\"bitsPerSample\":16,\"layout\":\"interleaved\"}", a_ch == 1 ? "mono" : "stereo", a_rate / 1000.0);
	/* Dolby Vision: one track, as both layers of profile 7 never come here. ATLVDEC_SF_DV=0: HDR10 */
	const char *no_dv = getenv("ATLVDEC_SF_DV");
	char dv[96] = "";
	if (o->dolby_profile && o->codec == AVD_CODEC_HEVC && caps.dolby_vision != 0 && !(no_dv && !strcmp(no_dv, "0")))
		snprintf(dv, sizeof(dv), ",\"DolbyHdrInfo\":{\"encryptionType\":\"clear\",\"profileId\":%u,\"trackType\":\"single\"}",
		         o->dolby_profile);
	char drm[160] = "", svp[48] = "";
	if ((o->drm_flags & AVD_DRM_SECURE_PIPELINE) && o->drm_type[0]) {
		char t[80];
		json_str(t, sizeof(t), o->drm_type);
		snprintf(drm, sizeof(drm), ",\"drm\":{\"type\":\"%s\"}", t);
		if (o->svp_version)
			snprintf(svp, sizeof(svp), ",\"svpVersion\":%u", o->svp_version);
	}
	/* Clear streams keep the provider name every webOS player already expects; only the secure DRM
	 * pipeline uses the app id. */
	const char *provider = drm[0] ? app : "webosatl";
	snprintf(p, n,
	         "{\"args\":[{\"mediaTransportType\":\"BUFFERSTREAM\",\"option\":{\"appId\":\"%s\"%s%s%s%s,"
	         "\"externalStreamingInfo\":{\"contents\":{\"codec\":{\"video\":\"%s\"%s},\"esInfo\":%s,\"format\":\"RAW\",\"provider\":\"%s\"%s%s},"
	         "\"streamQualityInfo\":true,\"streamQualityInfoNonFlushable\":true,\"audioSync\":%s,\"restartStreaming\":false%s,"
	         "\"bufferingCtrInfo\":{\"bufferMaxLevel\":0,\"bufferMinLevel\":0,\"preBufferByte\":0,\"qBufferLevelAudio\":0,\"qBufferLevelVideo\":0,"
	         "\"srcBufferLevelAudio\":{\"minimum\":1,\"maximum\":%d},\"srcBufferLevelVideo\":{\"minimum\":1,\"maximum\":8388608}}},"
	         "\"needAudio\":%s,\"queryPosition\":false,\"lowDelayMode\":%s,\"transmission\":{\"contentsType\":\"LIVE\"},"
	         "\"adaptiveStreaming\":{\"audioOnly\":false%s,\"maxWidth\":%d,\"maxHeight\":%d,\"maxFrameRate\":%d}}}]}",
	         app, win[0] ? ",\"windowId\":\"" : "", win, win[0] ? "\"" : "", drm, codec_name(o->codec), !audio ? "" : a_enc == 5 ? ",\"audio\":\"AC3\"" : a_enc == 6 ? ",\"audio\":\"AC3 PLUS\"" : ",\"audio\":\"PCM\"",
	         es, provider, pcm, dv, audio || env_on("ATLVDEC_SF_AUDIOSYNC") ? "true" : "false", svp, audio ? 1 << 20 : 32768, audio ? "true" : "false",
	         env_on("ATLVDEC_SF_LOWDELAY") ? "true" : "false",
	         o->fps_milli ? ",\"adaptiveResolution\":true" : "", mw, mh, mfps);
	lim_load.w = o->fps_milli ? (uint32_t)mw : 0, lim_load.h = (uint32_t)mh, lim_load.fps = mfps;
}

/* setHdrInfo for HDR10 / HLG (Kodi's payload; SEI units: chromaticity 1/50000 = MediaFormat's 0.00002, luminance
 * 1/10000 cd/m2, primaries in G, B, R order). Skipped without any SEI value: some TVs crash on an HDR message with
 * none, and the decoder still reads what the bitstream carries. Returns 0 when there is nothing to declare. */
static int build_hdr(char *p, size_t n, const struct avd_open *o)
{
	const char *type = o->transfer == 16 ? "HDR10" : o->transfer == 18 ? "HLG" : NULL;
	if (!type || !(o->has_mastering || o->has_light_level))
		return 0;
	char sei[512] = "";
	size_t k = 0;
#define ADD(key, v) k += snprintf(sei + k, sizeof(sei) - k, "%s\"%s\":%lld", k ? "," : "", key, (long long)(v))
	if (o->has_mastering) {
		static const int order[3] = {1, 2, 0}; /* G, B, R from R, G, B */
		char key[24];
		for (int i = 0; i < 3; i++) {
			snprintf(key, sizeof(key), "displayPrimariesX%d", i);
			ADD(key, o->primaries_xy[order[i]][0]);
			snprintf(key, sizeof(key), "displayPrimariesY%d", i);
			ADD(key, o->primaries_xy[order[i]][1]);
		}
		ADD("whitePointX", o->white_xy[0]);
		ADD("whitePointY", o->white_xy[1]);
		ADD("minDisplayMasteringLuminance", o->min_luminance);
		ADD("maxDisplayMasteringLuminance", (long long)o->max_luminance * 10000);
	}
	if (o->has_light_level) {
		ADD("maxContentLightLevel", o->max_cll);
		ADD("maxPicAverageLightLevel", o->max_fall);
	}
#undef ADD
	snprintf(p, n,
	         "{\"hdrType\":\"%s\",\"sei\":{%s},\"vui\":{\"transferCharacteristics\":%u,\"colorPrimaries\":%u,\"matrixCoeffs\":%u,"
	         "\"videoFullRangeFlag\":%s}}",
	         type, sei, o->transfer, o->primaries, o->matrix, o->full_range ? "true" : "false");
	return 1;
}

void avd_region_off(void);

static void place(void)
{
	if (!loaded || hidden)
		return;
	if (use_acb) {
		acb_place(area);
		return;
	}
	int src[4] = {0, 0, src_w ? (int)src_w : 1920, src_h ? (int)src_h : 1080};
	SDL_webOSSetExportedWindow(wid, src, area);
}

/* ------------------------------------------------------------------------------- Mode B: the app's audio (proto.h) */

static void aclock_publish(void)
{
	if (!ack)
		return;
	uint32_t run = 0;
	int64_t pos = 0, zero = 0;
	if (loaded && mode_b && a_attached && a_base_out >= 0) {
		if (playing && seg.live)
			run = 1, zero = clock_c_ns() + a_base_out * 1000;
		else /* paused, or Play was issued and no frame of this segment presented yet: the pipeline has not started */
			pos = hold_k_us - a_base_out;
	}
	if (pos < 0)
		pos = 0;
	volatile struct avd_aclock *k = ack;
	uint32_t q = __atomic_load_n(&ack->seq, __ATOMIC_RELAXED);
	__atomic_store_n(&ack->seq, q + 1, __ATOMIC_RELAXED);
	__atomic_thread_fence(__ATOMIC_RELEASE);
	k->gen = a_gen;
	k->state = run;
	k->pos_us = pos;
	k->zero_ns = zero;
	__atomic_store_n(&ack->seq, q + 2, __ATOMIC_RELEASE);
}

static void learn_load(const char *clock_path);

void sf_audio_clock_file(const char *path)
{
	int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
	if (fd < 0) {
		LOG("Mode B: cannot open the clock file %s: %s", path, strerror(errno));
		return;
	}
	void *m = ftruncate(fd, 4096) ? MAP_FAILED : mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	close(fd);
	if (m == MAP_FAILED) {
		LOG("Mode B: cannot map the clock file %s: %s", path, strerror(errno));
		return;
	}
	ack = m;
	learn_load(path);
	a_gen = ack->gen; /* go on from an earlier process's generations: a stale value is never taken for a new track's */
	if (ack->seq & 1)
		ack->seq++;
	aclock_publish();
}

static int b_audio_place(void);

static int64_t alead_us(void)
{
	static int64_t v = -1;
	if (v < 0) {
		const char *e = getenv("ATLVDEC_SF_ALEAD_MS");
		v = e && *e ? atoll(e) * 1000 : ALEAD_US;
	}
	return v;
}

static int64_t underrun_us(void)
{
	static int64_t v = -1;
	if (v < 0) {
		const char *e = getenv("ATLVDEC_SF_UNDERRUN_MS");
		v = e && *e ? atoll(e) * 1000 : UNDERRUN_US;
		if (v > alead_us())
			v = alead_us(); /* never more than is fed ahead of a held clock */
	}
	return v;
}

static int64_t starved_at_ns;

/* sf_tick: hold the clock at the end of the audio fed while the playing track has nothing more, play once it has */
static void a_underrun(int64_t now)
{
	if (!underrun_us() || !a_attached || !a_playing || a_base_out < 0 || !a_fed_frames)
		return;
	if (playing && !a_starved) {
		if (!seg.live)
			return;
		int64_t end = a_fed_end_out, wrote = a_base_out + a_fed_frames * 1000000 / a_rate;
		if (rsz.on && wrote > end) /* the flush took sound that a_refeed could not bring back: the app waits for its end */
			end = wrote;
		if (pos_out_us(now) < end - UNDERRUN_EARLY_US)
			return;
		a_starved = 1;
		starved_at_ns = now;
		ast.starved++;
		do_pause(now, "the app's audio ran out"); /* held where the pipeline is: raised to the end of the audio, the clock
		                                           * stepped back by that much once it played again (ExoPlayer's end of
		                                           * stream does not need the last ms: it counts them on from stop()) */
	} else if (!playing && a_starved && a_fed_end_out - hold_k_us >= underrun_us()) {
		/* also in a segment that showed nothing yet: one opened while the clock was held would never show anything */
		a_starved = 0;
		ast.starved_us += (now - starved_at_ns) / 1000;
		do_play(now, "the app's audio came again");
	}
}

static void aq_pop(void)
{
	free(aq[0].p);
	aq_bytes -= aq[0].len;
	aq_n--;
	memmove(aq, aq + 1, aq_n * sizeof(*aq));
}

static void feed_clear_prefix(const void *buf, uint32_t len, int64_t out_us, int es)
{
	char json[160];
	snprintf(json, sizeof(json), "{\"bufferAddr\":\"%p\",\"bufferSize\":%u,\"pts\":%lld,\"esData\":%d}", buf, len,
	         (long long) out_us * 1000, es);
	static _Alignas(8) unsigned char preply[32];
	memset(preply, 0, sizeof(preply));
	A.feed(preply, obj, json);
	if (A.legacy_feed_dtor)
		A.legacy_feed_dtor(preply);
}

/* The LG PlayReady decoder clones the rebuilt TEE context and keeps pointers into the pinned
 * VM allocations after A.feed() returns. Each run releases its temporary allocations itself; the
 * VM context (and its pinned state) lives for the loaded Starfish session and is destroyed once
 * the LG Unload call has completed. */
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

static const char *feed_es(const void *buf, uint32_t len, int64_t out_us, int es)
{
	uint8_t *fbuf = (uint8_t *) buf;
	uint32_t flen = len, plen = 0;
	if (es == 1) {
		int off = tg_vm_find((uint8_t *) buf, len, &plen);
		/* ATL prepends the first H.264/HEVC CSD NALs to the first AU; the TGVM SEI NAL
		 * follows them, so hand the clear CSD to Starfish as its own clear packet first. */
		if (off > 0) {
			feed_clear_prefix(buf, (uint32_t) off, out_us, es);
			buf = (const uint8_t *) buf + off;
			fbuf = (uint8_t *) buf;
		}
		if (off >= 0) {
			if (!vm_inited) {
				if (tg_vm_init(&vm)) return NULL;
				vm_inited = 1;
			}
			if (tg_vm_unwrap(&vm, fbuf, plen, &fbuf, &flen) < 0)
				return NULL;
		}
	}
	buf = fbuf;
	len = flen;
	char json[160];
	snprintf(json, sizeof(json), "{\"bufferAddr\":\"%p\",\"bufferSize\":%u,\"pts\":%lld,\"esData\":%d}", buf, len,
	         (long long)out_us * 1000, es);
	static _Alignas(8) unsigned char reply[32];
	memset(reply, 0, sizeof(reply));
	A.feed(reply, obj, json);
	const char *result = *(const char *const *)reply;
	if (es == 1) {
		if (!offered++)
			offered_ns = mono_ns();
		taken += result && strstr(result, "Ok");
	}
	if (A.legacy_feed_dtor && result) {
		static char legacy_result[128];
		snprintf(legacy_result, sizeof(legacy_result), "%s", result);
		A.legacy_feed_dtor(reply);
		return legacy_result;
	}
	return result;
}

static void ah_drop(int n)
{
	for (int i = 0; i < n; i++)
		free(ah[i].p);
	ah_n -= n;
	memmove(ah, ah + n, ah_n * sizeof(*ah));
}

static void ah_put(const uint8_t *p, uint32_t len, int64_t out, int64_t end, int64_t clk)
{
	int old = 0;
	while (old < ah_n && ah[old].end <= clk)
		old++;
	if (old)
		ah_drop(old);
	if (ah_n == ah_cap) {
		struct aheld *n = realloc(ah, (ah_cap + 32) * sizeof(*n));
		if (!n)
			return;
		ah = n, ah_cap += 32;
	}
	uint8_t *q = malloc(len);
	if (!q)
		return;
	memcpy(q, p, len);
	ah[ah_n++] = (struct aheld){q, len, out, end};
}

/* after a flush: what the pipeline held of the sound that goes on, at its old place */
static void a_refeed(int64_t clk)
{
	int n = 0;
	for (int i = 0; i < ah_n; i++) {
		if (ah[i].end <= clk || ah[i].end <= a_fed_end_out)
			continue;
		const char *r = feed_es(ah[i].p, ah[i].len, ah[i].out, 2);
		if (!r || !strstr(r, "Ok"))
			break;
		a_fed_end_out = ah[i].end;
		n++;
	}
	if (n)
		LOG("Mode B: %d pieces of the sound fed again after the flush, up to %.0f ms after the clock", n,
		    (a_fed_end_out - clk) / 1e3);
}

/* the queued audio up to ALEAD ahead of the clock (before its segment starts: of where it starts), in pieces of ACHUNK */
static void a_feed_some(void)
{
	if (!loaded || !mode_b || a_rate <= 0)
		return;
	int64_t now = mono_ns(), clk = playing ? pos_out_us(now) : hold_k_us;
	if (clk < seg.base)
		clk = seg.base;
	uint32_t fsz = 2 * a_ch, maxb = (uint32_t)(ACHUNK_US * a_rate / 1000000) * fsz;
	while (aq_n) {
		struct achunk *c = &aq[0];
		if (c->gen != a_gen) {
			aq_pop();
			continue;
		}
		if (a_base_out < 0) {
			if (!b_audio_place())
				break; /* where its segment starts is not known yet: the sound waits */
			aclock_publish();
		}
		int64_t f0 = c->frame0 + (a_enc == 1 ? c->off / fsz : 0), out = a_base_out + f0 * 1000000 / a_rate, ahead = out - clk;
		if (ahead > alead_us())
			break;
		uint32_t len = c->len - c->off;
		if (a_enc == 1 && len > maxb)
			len = maxb;
		const char *r = feed_es(c->p + c->off, len, out, 2);
		if (r && strstr(r, "BufferFull")) {
			ast.full++;
			break;
		}
		if (r && strstr(r, "Ok")) {
			ast.feeds++;
			if (ahead < 0)
				ast.late++;
			if (ast.feeds == 1 || ahead < ast.lead_min)
				ast.lead_min = ahead;
			if (ast.feeds == 1 || ahead > ast.lead_max)
				ast.lead_max = ahead;
			int64_t nf = a_enc == 1 ? len / fsz : c->samples, end = a_base_out + (f0 + nf) * 1000000 / a_rate;
			if (end > a_fed_end_out)
				a_fed_end_out = end;
			a_fed_frames = f0 + nf;
			ah_put(c->p + c->off, len, out, end, clk);
		} else if (++ast.errors <= 10) {
			LOG("audio Feed reply \"%.80s\"", r ? r : "(null)");
		}
		c->off += len;
		if (c->off >= c->len)
			aq_pop();
	}
}

/* silence from `from` to `to` on the timeline, before a segment's sound. ss4s: LG's pipeline starts showing video only
 * once its audio decoder has handed back a buffer, and the sound of a segment starts only when the decoder has had
 * time for the frames before the first shown one (b_anchor) */
static void a_silence(int64_t from, int64_t to)
{
	if (a_enc != 1 || a_rate <= 0 || a_ch <= 0) {
		if (a_enc != 1)
			LOG("Mode B: no silence before the sound (the track sends %s)", a_enc == 5 ? "AC-3" : "E-AC-3");
		return;
	}
	uint32_t fsz = 2 * a_ch, cap = (uint32_t)(250000LL * a_rate / 1000000) * fsz;
	void *z = calloc(1, cap);
	if (!z)
		return;
	int64_t at = from, n = 0;
	const char *r = "";
	while (at < to) {
		int64_t fr = (to - at) * a_rate / 1000000;
		uint32_t len = fr * fsz > cap ? cap : (uint32_t)fr * fsz;
		if (!len)
			break;
		r = feed_es(z, len, at, 2);
		if (!r || !strstr(r, "Ok"))
			break;
		at += (int64_t)(len / fsz) * 1000000 / a_rate;
		n++;
	}
	free(z);
	if (at > a_fed_end_out)
		a_fed_end_out = at;
	LOG("Mode B: %.0f ms of silence from %.3f s (%lld pieces)%s%.40s", (at - from) / 1e3, from / 1e6, (long long)n,
	    at < to ? ", stopped: " : "", at < to ? (r ? r : "(null)") : "");
}

static void a_new_gen(void)
{
	a_gen++;
	a_starved = 0;
	a_gen_played = 0;
	while (aq_n)
		aq_pop();
	ah_drop(ah_n);
	a_frames = a_fed_frames = 0;
	a_base_out = -1;
	aclock_publish();
}

static int pcm_rate_ok(uint32_t r)
{
	static const uint32_t ok[] = {8000, 12000, 16000, 22050, 24000, 32000, 44100, 48000};
	for (size_t i = 0; i < sizeof(ok) / sizeof(*ok); i++)
		if (r == ok[i])
			return 1;
	return 0;
}

/* A fresh pipeline in mid-stream gets the frames from the last key frame on, seconds behind the one the app shows now:
 * without a track they wait for that one, as after a seek, and those before it are decoded only. */
static int behind;

static void behind_wait(void)
{
	behind = 0;
	post_seek = 1;
	post_seek_ns = mono_ns();
	seek_dropped = 0;
}

void sf_behind(void)
{
	behind = 1;
	if (loaded && !mode_b)
		behind_wait();
}

static int do_load(int audio, char *msg, size_t n);
static int load_failed; /* a Load that waited for the audio track failed, with and without it */

int sf_load_failed(void)
{
	return load_failed;
}

static void pair_reset(void)
{
	pw_pts = pw_dec_max = INT64_MIN;
	pw_dec_n = 0;
	pw_last_due = pw_run_ns = 0;
}

/* a frame released while the Load waits: the first shown one is placed once it is done */
static void pair_due(int64_t due, int64_t pts)
{
	if (due) {
		int64_t gap = due - pw_last_due;
		pw_run_ns = gap > 0 && gap < SILENT_GAP_NS ? pw_run_ns + gap : 0;
		pw_last_due = due;
		if (pw_run_ns >= SILENT_NS)
			pair_deadline_ns = 0;
	}
	if (pw_pts != INT64_MIN)
		return;
	if (due)
		pw_due = due, pw_pts = pts;
	else if (pw_dec_n++, pw_dec_max == INT64_MIN || pts > pw_dec_max)
		pw_dec_max = pts;
}

int sf_audio_open(const struct avd_aopen *a, char *msg, size_t n)
{
	if (a->encoding == 5 || a->encoding == 6) {
		if (a->channels < 1 || a->channels > 8 || (a->rate != 32000 && a->rate != 44100 && a->rate != 48000))
			return snprintf(msg, n, "AC-3 / E-AC-3: 32-48 kHz, 1-8 channels only"), -3;
		if (getenv("ATLVDEC_SF_DOLBY") && !strcmp(getenv("ATLVDEC_SF_DOLBY"), "0"))
			return snprintf(msg, n, "AC-3 / E-AC-3 turned off (ATLVDEC_SF_DOLBY=0)"), -3;
	} else if (a->encoding != 1 || (a->channels != 1 && a->channels != 2) || !pcm_rate_ok(a->rate)) {
		return snprintf(msg, n, "16-bit PCM, mono or stereo, 8-48 kHz only"), -3;
	}
	if (pair_wait) {
		pair_wait = 0;
		a_rate = (int)a->rate, a_ch = (int)a->channels, a_enc = (int)a->encoding;
		if (do_load(1, msg, n)) {
			char m2[160];
			LOG("Mode B: the Load with audio failed (%s): video only", msg);
			if ((load_failed = !!do_load(0, m2, sizeof(m2))))
				LOG("Load failed: %s", m2);
			return -4;
		}
		LOG("Mode B: loaded with the app's audio (%s, %u Hz, %u channels)", a_enc == 5 ? "AC-3" : a_enc == 6 ? "E-AC-3" : "PCM",
		    a->rate, a->channels);
	} else if (loaded && mode_b) {
		if (a_attached && a_playing)
			return snprintf(msg, n, "another audio track plays here"), -2;
		if ((int)a->rate != a_rate || (int)a->channels != a_ch || (int)a->encoding != a_enc)
			return snprintf(msg, n, "this pipeline plays encoding %d, %d Hz, %d channels", a_enc, a_rate, a_ch), -4;
		LOG("Mode B: %s audio track (%u Hz, %u channels)", a_attached ? "the next" : "a new", a->rate, a->channels);
	} else {
		return snprintf(msg, n, "%s", loaded ? "the video was loaded without audio" : "no video waits for its audio"), -1;
	}
	a_attached = 1;
	a_playing = 0;
	a_new_gen();
	snprintf(msg, n, "ok gen %u", a_gen);
	return 0;
}

static int aq_reserve(void)
{
	if (aq_n < aq_cap)
		return 1;
	int capacity = aq_cap ? aq_cap * 2 : 64;
	struct achunk *entries = realloc(aq, capacity * sizeof(*entries));
	if (!entries)
		return 0;
	aq = entries;
	aq_cap = capacity;
	return 1;
}

void sf_audio_feed(const void *buf, uint32_t len)
{
	if (!a_attached || !mode_b || a_ch <= 0)
		return;
	uint32_t fsz = 2 * a_ch, samples;
	if (a_enc == 1) {
		len -= len % fsz;
		samples = len / fsz;
	} else { /* whole sync frames (atl_avb.c sends no other) */
		int64_t k = ac3_samples(buf, len);
		if (k < 0) {
			if (++ast.errors <= 10)
				LOG("audio: %u bytes that are not whole %s frames: dropped", len, a_enc == 5 ? "AC-3" : "E-AC-3");
			return;
		}
		samples = (uint32_t)k;
	}
	if (!len)
		return;
	if (len > AQ_MAX_BYTES - aq_bytes || !aq_reserve()) {
		ast.dropped++;
		a_frames += samples; /* the frames after it keep their place */
		return;
	}
	uint8_t *p = malloc(len);
	if (!p) {
		ast.dropped++;
		a_frames += samples;
		return;
	}
	memcpy(p, buf, len);
	aq[aq_n++] = (struct achunk){p, len, 0, a_frames, samples, a_gen};
	aq_bytes += len;
	a_frames += samples;
	a_feed_some();
}

void sf_audio_play(void)
{
	a_playing = 1;
	a_starved = 0;
	if (loaded && mode_b && !playing) {
		a_feed_some();
		do_play(mono_ns(), "the audio track plays");
	}
}

void sf_audio_pause(void)
{
	a_playing = 0;
	a_starved = 0;
	if (loaded && mode_b && (playing || acb_play_pending))
		do_pause(mono_ns(), "the audio track paused");
}

void sf_audio_flush(void)
{
	if (a_attached)
		a_new_gen();
}

void sf_audio_close(void)
{
	if (!a_attached)
		return;
	a_attached = a_playing = a_starved = acb_play_pending = 0;
	while (aq_n)
		aq_pop();
	aclock_publish();
	LOG("Mode B: the audio track went away");
}

int sf_is_mode_b(void)
{
	return (loaded && mode_b) || pair_wait;
}

int sf_audio_alive(void)
{
	return a_attached && mode_b && loaded;
}

/* ------------------------------------------------------------------------ Mode B: segments (the Load and each seek) */

/* A segment is what plays from the Load or a seek on. Players decode from the key frame before the position they
 * start at and show nothing before it (frames released with render=false): in long-GOP streams 127-187 frames,
 * 5-8 s. Up to 0.2.200 they waited in atlvdec's queue until the app showed its first frame and were then fed while the
 * sound already played: the decoder was still busy with them, the picture started late and the sink dropped up to 178
 * frames; and what the pipeline held from before the seek (~250 ms of sound, ~300 ms of picture) played after it.
 *   - A seek flushes the pipeline (ATLVDEC_SF_SEEK: "flush", the default, Kodi's flush with setTimeToDecode at the
 *     clock; "seek", Starfish's Seek; "splice", nothing flushed: what was fed plays out and the new content goes after
 *     it, as when the app replaces its codec). The timeline goes on from where the clock was held: Nuvio found LG's
 *     flush keeps the pipeline's timeline, which a continuous timeline needs.
 *   - Decode-only frames are fed as soon as the app has released them, behind the clock (decoded, never shown), in the
 *     order of their pts. H.264 ones that no other frame refers to are not fed at all (ATLVDEC_SF_SKIP=0 feeds them).
 *   - The first frame the app shows places the segment: it and the segment's sound go to `base`, after the clock by
 *     the time the decoder takes for the frames before it (ATLVDEC_SF_DEC_FPS frames a second), silence before it.
 *   - The clock the app reads holds at the start of its track until the pipeline presents a frame after Play (at most
 *     LIVE_WAIT): the app's picture and sound wait for the decoder, as on Android.
 *   - Picture and sound then share the pipeline's clock. What is left is where the sound starts against the picture:
 *     the app's track starts with its first audio frame at or after the position (an AAC frame is 21 ms), the picture
 *     with its first video frame there (up to 42 ms at 24 fps); on the TV the picture came 21-28 ms after the app's
 *     due times. ATL gives the app the pipeline's position with no latency of its own, so the due times say where the
 *     picture belongs: from 1 s after the clock runs (ATL's position eases into a new clock over ~0.2 s: measured
 *     earlier it was 23 ms off in avbtest), the median error of ALIGN_N of them moves the video onto them, once a
 *     segment, by at most ALIGN_MAX. */
#define DEC_FPS 200                /* frames a second the decoder gets through when fed at once (ATLVDEC_SF_DEC_FPS) */
#define DEC_SQUEEZE 16             /* decode-only frames: 1/16 of their spacing in the content ... */
#define DEC_ROOM_US 1000000LL      /* ... within this much behind the clock */
#define ALLOW_MAX_US 3000000LL
#define GO_ON_BACK_US 10000000LL    /* a resized stream goes on with the sound if its first frame belongs this near the clock */
#define GO_ON_AHEAD_US 3000000LL
#define GO_ON_SAME_US 1000000LL     /* a flush at the same size while the sound goes on (the app chose its tracks again) */
#define LIVE_WAIT_NS 3000000000LL
#define REPLAY_NS 1500000000LL     /* no frame this long after Play: Play once more (Nuvio: after a flush Play is needed) */

enum { SEEK_FLUSH, SEEK_SEEK, SEEK_SPLICE };

static int seek_how(void)
{
	static int m = -1;
	if (m < 0) {
		const char *e = getenv("ATLVDEC_SF_SEEK");
		m = e && !strcmp(e, "splice") ? SEEK_SPLICE : e && !strcmp(e, "seek") ? SEEK_SEEK : SEEK_FLUSH;
		if (m == SEEK_SEEK && !A.seek)
			m = SEEK_FLUSH;
		if (m == SEEK_FLUSH && !A.flush)
			m = SEEK_SPLICE;
	}
	return m;
}

static const char *seek_name(int m)
{
	return m == SEEK_FLUSH ? "flush" : m == SEEK_SEEK ? "Seek" : "splice";
}

/* What the pipeline does is learnt from the segments that play and kept next to the clock file (<socket>.clock.sf,
 * for the next videos of the app; atlvdec runs a process per video): whether Play starts its clock at once or only
 * once its first frame is decoded (then the decoder needs no time before base: the pipeline waits for it, as when it
 * decodes the frames below the segment's start while paused), for each kind of segment, and the decoder's time per
 * frame (raised when shown frames were dropped at a segment's start). */
enum { SEG_LOAD, SEG_SEEK, SEG_SPLICE };
static struct {
	int waits[3];  /* -1 not known, 0 the clock starts at Play, 1 it waits for the first frame */
	int64_t dec_us;
	int resize;    /* another size on the loaded pipeline: -1 not tried yet, 0 it showed nothing, 1 it works */
} learnt = {{-1, -1, -1}, -1, -1};
static char learn_path[300];

static int64_t dec_frame_us(void)
{
	if (learnt.dec_us < 0) {
		const char *e = getenv("ATLVDEC_SF_DEC_FPS");
		int f = e && *e ? atoi(e) : DEC_FPS;
		learnt.dec_us = f > 0 ? 1000000 / f : 0;
	}
	return learnt.dec_us;
}

static void learn_load(const char *clock_path)
{
	snprintf(learn_path, sizeof(learn_path), "%s.sf", clock_path);
	FILE *f = fopen(learn_path, "r");
	if (!f)
		return;
	int a, b, c;
	long long d;
	if (fscanf(f, "waits %d %d %d dec_us %lld", &a, &b, &c, &d) == 4 && !getenv("ATLVDEC_SF_DEC_FPS")) {
		learnt.waits[0] = a, learnt.waits[1] = b, learnt.waits[2] = c, learnt.dec_us = d;
		LOG("Mode B: learnt: Play waits for the first frame: Load %d, seek %d, splice %d (-1 not known); decoder %lld us a frame",
		    a, b, c, d);
	}
	if (fscanf(f, " resize %d", &a) == 1)
		learnt.resize = a;
	fclose(f);
}

static void learn_save(void)
{
	if (!learn_path[0])
		return;
	FILE *f = fopen(learn_path, "w");
	if (f) {
		fprintf(f, "waits %d %d %d dec_us %lld\nresize %d\n", learnt.waits[0], learnt.waits[1], learnt.waits[2],
		        (long long)dec_frame_us(), learnt.resize);
		fclose(f);
	}
}

static int64_t vlead_us(void)
{
	static int64_t v = -1;
	if (v < 0)
		v = getenv("ATLVDEC_SF_LEAD_MS") ? atoll(getenv("ATLVDEC_SF_LEAD_MS")) * 1000 : LEAD_US;
	return v;
}

/* an H.264 access unit that no other frame refers to (nal_ref_idc 0) and that carries no parameter sets */
static int h264_disposable(const uint8_t *p, uint32_t n)
{
	for (uint32_t i = 0; i + 3 < n; i++) {
		if (p[i] || p[i + 1] || p[i + 2] != 1)
			continue;
		uint8_t h = p[i + 3];
		int t = h & 0x1f;
		if (t == 5 || t == 7 || t == 8 || t == 15)
			return 0;
		if (t >= 1 && t <= 4)
			return (h & 0x60) == 0; /* every slice of a picture has the same nal_ref_idc */
		i += 3;
	}
	return 0;
}

static int skip_on(void)
{
	static int v = -1;
	if (v < 0)
		v = !(getenv("ATLVDEC_SF_SKIP") && !strcmp(getenv("ATLVDEC_SF_SKIP"), "0"));
	return v;
}

static void seg_open(int load, int how)
{
	int64_t now = mono_ns(), clk = playing ? pos_out_us(now) : hold_k_us;
	int n = seg.n;
	if (!load && seg.anchor_pts != INT64_MIN && !seg.guessed && a_attached && a_base_out >= 0) {
		cont.valid = 1, cont.gen = a_gen, cont.a_base = a_base_out;
		cont.shift = shift_us + corr_left_us;
	}
	memset(&seg, 0, sizeof(seg));
	seg.n = load ? 0 : n + 1;
	seg.kind = load ? SEG_LOAD : how == SEEK_SPLICE ? SEG_SPLICE : SEG_SEEK;
	seg.base = -1;
	seg.key_pts = seg.dec_max = seg.anchor_pts = INT64_MIN;
	seg.open_ns = now;
	seg.audio_free = 1;
	lone_from_ns = lone_last_ns = 0;
	lone_ran = 0;
	seg.dec_hi = clk >= 2000 ? clk - 1000 : 0; /* the Load's: at 0, where the clock starts */
	seg.dec_lo = seg.dec_hi > DEC_ROOM_US ? seg.dec_hi - DEC_ROOM_US : 0;
	pthread_mutex_lock(&mu);
	seg.drop0 = ev_dropped_all;
	seg.disp0 = ev_displayed_all;
	pthread_mutex_unlock(&mu);
	ring_n = ring_i = 0; /* pts after a seek may repeat old ones */
	head_pts = head_out = gate_pts = INT64_MIN;
	corr_left_us = corr_until_pts = 0;
	corr_fast = 0;
	if (!load && how != SEEK_SPLICE && a_base_out >= 0 && !a_gen_played) {
		/* this track's sound was placed (it came before the video's flush) and the flush took it: it starts with the
		 * segment, the part fed is silence */
		a_base_out = -1;
		LOG("Mode B: the sound of track generation %u goes to the new segment", a_gen);
	}
	LOG("Mode B: segment %d (%s), clock at %.3f s", seg.n, load ? "Load" : seek_name(how), clk / 1e6);
}

/* the first frame the app shows (or, after POST_SEEK_WAIT, the next AU): where the segment starts */
static void b_anchor(int64_t pts, int64_t now, const char *why)
{
	int64_t clk = playing ? pos_out_us(now) : hold_k_us;
	/* the decode-only frames not fed yet are skipped as often as those fed so far */
	unsigned long seen = seg.dec_fed + seg.dec_skipped, n = seg.dec_released > seen ? seg.dec_released : seen;
	double keep = seen ? (double)seg.dec_fed / seen : 1.0;
	int64_t allow = learnt.waits[seg.kind] == 1 ? 0 : (int64_t)((n * keep + 1) * dec_frame_us());
	if (allow > ALLOW_MAX_US)
		allow = ALLOW_MAX_US;
	seg.allow = allow;
	if ((rsz.on || (seg.n && !seg.guessed)) && cont.valid && a_attached && cont.gen == a_gen && cont.a_base == a_base_out) {
		/* the sound goes on, so the place of this frame is known: the frames of the old size already fed are shown
		 * until the first new one after them, those before it are decoded only */
		int64_t at = pts + cont.shift, half = (frame_us > 0 ? frame_us : 40000) / 2;
		if (at > clk - (rsz.on ? GO_ON_BACK_US : GO_ON_SAME_US) && at < clk + (rsz.on ? GO_ON_AHEAD_US : GO_ON_SAME_US)) {
			int64_t b = clk + (playing ? FEED_LEAD_US : 0) + allow;
			if (at < b && allow) /* the app starts at a key frame behind the sound: decoded first, up to there */
				b += (b - at) / (2 * half) * dec_frame_us();
			if (fed_max_out_us + half > b)
				b = fed_max_out_us + half;
			seg.base = at > b ? at : b;
			shift_us = cont.shift;
			seg.anchor_pts = seg.base - shift_us;
			seg.audio_free = 0;
			seg.guessed = 0; /* the sound says where it belongs, whether the app has shown a frame yet or not */
			have_shift = 1;
			LOG("Mode B: segment %d goes on with the sound: the frame at %.3f s belongs to %.3f s of the timeline, shown "
			    "from %.3f s on, %.0f ms after the clock (%lu decode-only frames released before it)", seg.n, pts / 1e6,
			    at / 1e6, seg.base / 1e6, (seg.base - clk) / 1e3, seg.dec_released);
			resize_placed(seg.base);
			aclock_publish();
			return;
		}
	}
	int64_t base = clk + SPLICE_GAP_US + allow, fed = fed_max_out_us > a_fed_end_out ? fed_max_out_us : a_fed_end_out;
	if (fed + SPLICE_GAP_US > base)
		base = fed + SPLICE_GAP_US; /* after what the pipeline still holds (splice) */
	seg.anchor_pts = pts;
	seg.base = base;
	have_shift = 1;
	shift_us = base - pts;
	LOG("Mode B: segment %d starts with the frame at %.3f s (%s), at %.3f s of the timeline: %.0f ms after the clock "
	    "(%lu decode-only frames released before it, %lu fed, %lu not fed), %.0f ms after it opened",
	    seg.n, pts / 1e6, why, base / 1e6, (base - clk) / 1e3, seg.dec_released, seg.dec_fed, seg.dec_skipped,
	    (now - seg.open_ns) / 1e6);
	a_silence(clk > a_fed_end_out ? clk : a_fed_end_out, base);
	resize_placed(base);
	aclock_publish();
}

/* a_feed_some: where the sound of the current track generation starts */
static int b_audio_place(void)
{
	if (seg.audio_free) {
		if (seg.base < 0)
			return 0;
		seg.audio_free = 0;
		a_base_out = seg.base;
		LOG("Mode B: the sound of track generation %u starts at %.3f s (segment %d)", a_gen, a_base_out / 1e6, seg.n);
		return 1;
	}
	/* another track while the video goes on (the app chose another audio track): after the sound fed, never closer
	 * than FEED_LEAD to the clock */
	int64_t c = playing ? pos_out_us(mono_ns()) + FEED_LEAD_US : hold_k_us;
	a_base_out = a_fed_end_out > c ? a_fed_end_out : c;
	LOG("Mode B: the sound of track generation %u goes on at %.3f s", a_gen, a_base_out / 1e6);
	return 1;
}

static int b_feed(const void *buf, uint32_t len, int64_t pts)
{
	int64_t now = mono_ns(), out = ring_find(pts); /* a retried AU (BufferFull) keeps its place */
	if (out == INT64_MIN) {
		if (seg.key_pts == INT64_MIN)
			seg.key_pts = pts;
		if (seg.anchor_pts == INT64_MIN && (seg.dec_max == INT64_MIN || pts > seg.dec_max)) {
			int64_t waited = now - seg.open_ns;
			if (waited < POST_SEEK_WAIT_NS ||
			    (waited < POST_SEEK_MAX_NS && seg.dec_last_ns && now - seg.dec_last_ns < POST_SEEK_STALL_NS))
				return 1; /* waits in atlvdec's queue: the app has not released it, shown or not is not known */
			char why[96];
			snprintf(why, sizeof(why), "no frame shown within %.1f s%s", waited / 1e9,
			         waited >= POST_SEEK_MAX_NS ? "" : ", the app stopped releasing frames: a guess");
			seg.guessed = 1;
			b_anchor(pts, now, why);
		}
		if (seg.anchor_pts == INT64_MIN || pts < seg.anchor_pts) { /* decode only */
			if (cur.codec == AVD_CODEC_H264 && skip_on() && h264_disposable(buf, len)) {
				seg.dec_skipped++;
				return 0;
			}
			out = seg.dec_lo + (pts > seg.key_pts ? (pts - seg.key_pts) / DEC_SQUEEZE : 0);
			if (out > seg.dec_hi)
				out = seg.dec_hi;
			ring_put(pts, out);
		} else {
			out = on_timeline(pts, 0);
		}
	}
	int shown = seg.base >= 0 && out >= seg.base;
	if (shown && vlead_us() > 0) { /* at most LEAD ahead of the clock, or of the segment's start before it gets there */
		int64_t clk = playing ? pos_out_us(now) : hold_k_us, gate = pts == gate_pts && gate_us < out ? gate_us : out;
		if (clk < seg.base)
			clk = seg.base;
		if (gate - clk > vlead_us()) {
			st.lead++;
			return 1;
		}
	}
	const char *s = feed_es(buf, len, out, 1);
	if (s && strstr(s, "BufferFull")) {
		st.full++;
		return 1;
	}
	if (s && strstr(s, "Ok")) {
		st.feeds++;
		if (!shown)
			seg.dec_fed++;
		else if (out > fed_max_out_us)
			fed_max_out_us = out;
		if (++feeds_total <= 3)
			LOG("Feed #%lu: %u bytes, pts %.3f s -> %.3f s", feeds_total, len, pts / 1e6, out / 1e6);
		return 0;
	}
	if (++st.errors <= 10)
		LOG("Feed reply \"%.80s\"", s ? s : "(null)");
	return -1;
}

static int cmp64(const void *a, const void *b)
{
	int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
	return x < y ? -1 : x > y;
}

/* Mode B without a track in the pipeline: the audio track starts and stops the clock, but the next video on a loaded
 * pipeline can have none, or one this pipeline does not take (44.1 kHz after 48 kHz, mono, AC-3): it plays on ALSA. The
 * clock then stood still for good: sound, and a black or frozen picture. Such a video runs on the app's release times
 * alone: it starts LONE_WAIT after the first shown frame (its track may still come) and holds when they stop. */
#define LONE_WAIT_NS 500000000LL

/* it starts up to a second after its due times: b_due moves it onto them, at 2x. A move cut short by a pause was measured
 * against the due times before it: its rest put every later frame behind the clock, dropped, and with no frame shown
 * nothing was measured again. For the same reason the move starts here when the clock ran past the last released frame */
static void lone_align(void)
{
	seg.guessed = 1;
	seg.aligned = seg.late = seg.err_n = 0;
	corr_left_us = hold_k_us > lone_out ? hold_k_us - lone_out : 0;
	corr_fast = corr_left_us > 0;
	corr_until_pts = corr_left_us ? INT64_MAX : INT64_MIN;
}

static void lone_due(int64_t now, int64_t due, int64_t pts)
{
	if (seg.anchor_pts == INT64_MIN)
		return;
	if (due) { /* also while a track plays: it can go away without a pause, and the clock runs on */
		int64_t out = ring_find(pts);
		lone_out = out == INT64_MIN ? pts + shift_us : out;
		lone_last_ns = now;
	}
	if (a_attached) {
		lone_from_ns = 0;
		lone_ran = 0;
		return;
	}
	if (!due)
		return;
	if (!lone_from_ns)
		lone_from_ns = now;
	if (!lone_ran && now - lone_from_ns <= LONE_WAIT_NS)
		return;
	seg.audio_free = 0; /* the clock is past the segment's start: a track that comes now starts at the clock */
	if (!playing) {
		lone_ran = 1;
		lone_align();
		do_play(now, "no audio track in this pipeline: the video runs alone");
	}
}

/* the app stopped releasing frames (paused): hold before the pipeline runs past the last one, as Mode A. A track that
 * went away without a pause leaves the clock running: it is held only after LONE_GAP, as the app may be replacing the
 * track, and the picture plays on meanwhile. */
#define LONE_GAP_NS 1000000000LL
static void lone_tick(int64_t now)
{
	int64_t fu = frame_us ? frame_us : 33367, quiet = 5 * fu * 1000 / 2 > 100000000LL ? 5 * fu * 1000 / 2 : 100000000LL;
	if (!playing || a_attached || seg.anchor_pts == INT64_MIN || !lone_last_ns || pos_out_us(now) <= lone_out + fu ||
	    now - lone_last_ns <= (lone_ran ? quiet : LONE_GAP_NS))
		return;
	lone_ran = 1; /* the next frame starts it again at once */
	do_pause(now, "the app stopped releasing frames");
	lone_align();
}

static void b_due(int64_t due, int64_t pts)
{
	int64_t now = mono_ns();
	st.dues++;
	lone_due(now, due, pts);
	if (seg.anchor_pts == INT64_MIN) {
		if (!due) {
			seg.dec_released++;
			seg.dec_last_ns = now;
			if (seg.dec_max == INT64_MIN || pts > seg.dec_max)
				seg.dec_max = pts;
			return;
		}
		b_anchor(pts, now, "the first frame the app shows");
		return; /* the app shows it at once (paused, it renders the first frame): its due time says nothing */
	}
	if (!due || !playing || !seg.live || now - seg.z_ref_ns < ALIGN_AFTER_NS || clock_samples() < 2)
		return;
	int64_t out = ring_find(pts);
	if (out == INT64_MIN)
		out = pts + shift_us;
	if (out < seg.base)
		return;
	due += getenv("ATLVDEC_SF_SYNC_MS") ? atoll(getenv("ATLVDEC_SF_SYNC_MS")) * 1000000LL : 0;
	int64_t err = clock_c_ns() + out * 1000 - due; /* > 0: the pipeline shows this frame after its due time */
	st.timed++;
	st.err_abs_sum += err < 0 ? -err : err;
	if ((err < 0 ? -err : err) > st.err_max)
		st.err_max = err < 0 ? -err : err;
	if (env_on("ATLVDEC_SF_DEBUG"))
		LOG("due pts %.3f s: error %+.1f ms", pts / 1e6, err / 1e6);
	if (corr_left_us || pts < corr_until_pts)
		return; /* a move under way: frames fed before it ends say nothing of the next one */
	if (seg.err_n >= ALIGN_N) {
		if (seg.late || now - seg.late_from_ns < ALIGN_LATE_NS)
			return; /* aligned, until the late check */
		seg.late = 1;
		seg.err_n = 0;
	}
	seg.err[seg.err_n++] = err;
	if (seg.err_n < ALIGN_N)
		return;
	int64_t e[ALIGN_N];
	memcpy(e, seg.err, sizeof(e));
	qsort(e, ALIGN_N, sizeof(*e), cmp64);
	int64_t med = (e[ALIGN_N / 2 - 1] + e[ALIGN_N / 2]) / 2;
	if (!seg.guessed && !seg.late && now - seg.z_ref_ns < ALIGN_SETTLE_MAX_NS) {
		int64_t d = med - seg.set_med;
		int settled = seg.set_ns && now - seg.set_ns >= ALIGN_SETTLE_NS && d <= ALIGN_SETTLED_NS && d >= -ALIGN_SETTLED_NS;
		if (!settled) {
			if (!seg.set_ns || now - seg.set_ns >= ALIGN_SETTLE_NS)
				seg.set_med = med, seg.set_ns = now;
			memmove(seg.err, seg.err + 1, (ALIGN_N - 1) * sizeof(*seg.err));
			seg.err_n--;
			return;
		}
	}
	int64_t lim = (seg.guessed ? ALIGN_GUESS_MAX_US : ALIGN_MAX_US) * 1000;
	int64_t drift = clock_c_ns() - seg.z_ref;
	int stale = !seg.guessed && now - seg.z_ref_ns < ALIGN_FRESH_NS && (drift > ALIGN_DRIFT_NS || drift < -ALIGN_DRIFT_NS);
	int move = !stale && (med > DEADBAND_NS || med < -DEADBAND_NS) && med <= lim && med >= -lim &&
	           !(getenv("ATLVDEC_SF_ALIGN") && !strcmp(getenv("ATLVDEC_SF_ALIGN"), "0"));
	if (move) {
		corr_left_us = -med / 1000;
		corr_until_pts = INT64_MAX;
		corr_fast = seg.guessed;
		st.corrections++;
	}
	seg.aligned++;
	if (seg.late)
		seg.late = stale ? 0 : 2;
	if (stale)
		seg.late_from_ns = seg.z_ref_ns; /* measured again 11 s after the app's clock started, its timestamp new then */
	LOG("Mode B: segment %d: the pipeline shows frames %+.1f ms after the app's due times (median of %d%s; the clock "
	    "estimate moved %+.1f ms since the app's clock last started)%s%s", seg.n, med / 1e6, ALIGN_N, seg.late ? ", 11 s on" : "",
	    drift / 1e6, move ? ": the video moves onto them"
	                      : stale ? ": not moved, the app's audio timestamp is older than that: checked again 11 s on" : "",
	    seg.guessed ? " (its start was a guess)" : "");
	if (move && seg.guessed && seg.aligned < ALIGN_GUESS_TIMES)
		seg.err_n = 0; /* measured again once the move is done */
}

/* a seek before a frame of the new size was shown: it is waited for again from there on. The stream closed or was
 * replaced: nothing is known, the next one is tried */
static void resize_again(int closed)
{
	if (!rsz.on)
		return;
	kept_clear();
	rsz.from_out = INT64_MIN;
	rsz.ran_ns = 0;
	rsz.on = !closed;
}

/* how: a seek (seek_how()) or SEEK_SPLICE (the app replaced its codec: nothing is flushed, the sound plays on) */
static void b_flush(int how)
{
	int64_t now = mono_ns();
	resize_again(0);
	if (how != SEEK_SPLICE && playing)
		do_pause(now, "seek");
	char js[64];
	if (how == SEEK_SEEK) {
		long long ms = (hold_k_us + SPLICE_GAP_US) / 1000;
		snprintf(js, sizeof(js), "%lld", ms);
		int rc = A.seek(obj, js) & 0xFF;
		LOG("Mode B: Seek(\"%s\") -> %d", js, rc);
		if (rc)
			hold_k_us = ms * 1000;
		else
			how = A.flush ? SEEK_FLUSH : SEEK_SPLICE;
	}
	if (how == SEEK_FLUSH) {
		int rc = A.flush(obj) & 0xFF;
		LOG("Mode B: flush -> %d", rc);
		if (!rc)
			how = SEEK_SPLICE;
		else if (A.ttd && !(getenv("ATLVDEC_SF_TTD") && !strcmp(getenv("ATLVDEC_SF_TTD"), "0"))) {
			snprintf(js, sizeof(js), "{\"position\":%lld}", (long long)hold_k_us * 1000);
			LOG("Mode B: setTimeToDecode %s -> %d", js, A.ttd(obj, js) & 0xFF);
		}
	}
	if (how != SEEK_SPLICE)
		fed_max_out_us = a_fed_end_out = hold_k_us; /* the pipeline holds nothing now */
	seg_open(0, how);
	if (how != SEEK_SPLICE && a_attached && a_playing)
		do_play(now, "the track plays on through the seek");
}

static void b_tick(int64_t now)
{
	if (playing && !seg.live) {
		pthread_mutex_lock(&mu);
		int n = fr_n;
		int64_t fo = fr_first_out_us, fa = fr_first_at_ns;
		pthread_mutex_unlock(&mu);
		if (n) {
			seg.live = 1;
			seg.live_ns = now;
			seg.z_ref = clock_c_ns(), seg.z_ref_ns = seg.late_from_ns = now;
			/* how long after Play the pipeline's clock started: Play + wait + (fo - the clock at Play) */
			int64_t wait = (fa - seg.play_ns) - (fo - seg.play_hold) * 1000;
			LOG("Mode B: segment %d: first frame presented %.0f ms after Play, at %.3f s of the timeline (the segment "
			    "starts at %.3f s%s): the clock started %.0f ms after Play", seg.n, (fa - seg.play_ns) / 1e6, fo / 1e6,
			    seg.base / 1e6, seg.base >= 0 && fo < seg.base ? ": a decode-only frame was shown" : "", wait / 1e6);
			int w = wait > 100000000LL ? 1 : wait < 50000000LL ? 0 : learnt.waits[seg.kind];
			if (seg.base >= 0 && fo >= seg.base && w != learnt.waits[seg.kind]) {
				learnt.waits[seg.kind] = w;
				learn_save();
				LOG("Mode B: learnt: after a %s, Play %s", seg.kind == SEG_LOAD ? "Load" : seg.kind == SEG_SEEK ? "seek" : "splice",
				    w ? "waits for the first frame (no time for the decoder before a segment's start)"
				      : "starts the clock at once (the decoder gets its time before a segment's start)");
			}
		} else if (now - seg.play_ns > LIVE_WAIT_NS) {
			seg.live = 1;
			seg.live_ns = now;
			seg.z_ref = clock_c_ns(), seg.z_ref_ns = seg.late_from_ns = now;
			LOG("Mode B: segment %d: no frame presented %.1f s after Play: the clock runs from the Play", seg.n,
			    (now - seg.play_ns) / 1e9);
		} else if (!seg.replayed && now - seg.play_ns > REPLAY_NS) {
			seg.replayed = 1;
			LOG("Mode B: no frame presented %.1f s after Play: Play once more -> %d", (now - seg.play_ns) / 1e9,
			    A.play(obj) & 0xFF);
		}
	}
	if (seg.live && !seg.reported && now - seg.live_ns > 2000000000LL) {
		seg.reported = 1;
		pthread_mutex_lock(&mu);
		long long di = ev_displayed_all - seg.disp0, dr = ev_dropped_all - seg.drop0;
		pthread_mutex_unlock(&mu);
		LOG("Mode B: segment %d so far: the sink displayed %lld frames and dropped %lld (%lu decode-only fed)", seg.n, di,
		    dr, seg.dec_fed);
		/* more dropped than the decode-only frames: shown ones came late, the decoder needed more than its time */
		long long extra = dr - (long long)seg.dec_fed;
		if (extra > 2 && seg.allow > 0 && learnt.waits[seg.kind] != 1 && dec_frame_us() < 50000) {
			int64_t f = frame_us > 0 ? frame_us : 40000;
			learnt.dec_us = dec_frame_us() + extra * f / ((int64_t)seg.dec_fed + 1);
			if (learnt.dec_us > 50000)
				learnt.dec_us = 50000;
			learn_save();
			LOG("Mode B: learnt: the decoder takes %lld us a frame", (long long)learnt.dec_us);
		}
	}
	a_feed_some();
	a_underrun(now);
	aclock_publish();
}

/* ---------------------------------------------------------------------------------------------------------- API */

static int constructed; /* StarfishMediaAPIs objects constructed in this process */

int sf_need_fresh(void)
{
	/* the TV (43UR7500, webOS TV 10.3.1, 2026-11-02): the second StarfishMediaAPIs constructor in one process threw
	 * std::runtime_error "LSRegisterPubPriv FAILED" (the pipeline's luna registration), which killed the helper and
	 * sent every later video to FFmpeg. atlvdec runs each pipeline in a fresh process instead (re-exec, see
	 * atlvdec.c). ATLVDEC_SF_SAMEPROC=1 keeps the old behaviour. */
	const char *e = getenv("ATLVDEC_SF_SAMEPROC");
	return constructed > 0 && !(e && !strcmp(e, "1"));
}

/* Call after retiring ev_epoch under mu. No callback can queue more data. */
static void close_plane(void)
{
	free(ev_video);
	free(ev_audio);
	ev_video = ev_audio = NULL;
	acb_stop();
}

/* Load (Mode B: with the app's audio, a_rate / a_ch) the stream in `cur` */
static int do_load(int audio, char *msg, size_t n)
{
	const struct avd_open *o = &cur;
	if (sf_need_fresh()) { /* a refused Load, tried again without its sound or Dolby Vision: a second object kills us */
		snprintf(msg, n, "Starfish Load refused the stream, and this process had its one pipeline");
		return -1;
	}
	if (use_acb && acb_start(getenv("APPID"), msg, n))
		return -1;
	constructed++;
	void *ob = NULL;
	if (posix_memalign(&ob, 16, OBJ_SIZE)) {
		acb_stop();
		snprintf(msg, n, "out of memory");
		return -1;
	}
	memset(ob, 0, OBJ_SIZE);
	char payload[2048];
	build_load(payload, sizeof(payload), o, audio);
	LOG("Load %s", payload);
	A.ctor(ob, NULL); /* uid NULL: register on the pre-authorised media namespace */
	A.notify_fg(ob);
	if (use_acb && acb_bind(ob, msg, n)) {
		A.dtor(ob);
		free(ob);
		acb_stop();
		return -1;
	}
	pthread_mutex_lock(&mu);
	ev_epoch = ++epoch;
	ev_load_completed = ev_unload_completed = ev_first_frame = ev_eos = ev_error = 0;
	offered = taken = 0;
	fr_n = fr_i = 0;
	fr_last_out_us = 0;
	ev_displayed = ev_dropped = ev_frameready = 0;
	pthread_mutex_unlock(&mu);
	if (use_acb)
		caps_trial(TRIAL_START);
	int64_t t = mono_ns();
	int ok = A.load(ob, payload, on_event, (void *)(uintptr_t)epoch) & 0xFF;
	LOG("Load -> %d (%.1f ms)", ok, (mono_ns() - t) / 1e6);
	if (!ok) { /* the block stays allocated: callbacks may still name it */
		pthread_mutex_lock(&mu);
		ev_epoch = 0;
		pthread_mutex_unlock(&mu);
		close_plane();
		caps_trial(cur.dolby_profile ? TRIAL_CLOSED : TRIAL_FAILED);
		if (cur.dolby_profile == 8) { /* its base layer is HDR10, HLG or SDR: every HEVC decoder shows it */
			LOG("Load refused with Dolby Vision: once more without it");
			cur.dolby_profile = 0;
			return do_load(audio, msg, n);
		}
		snprintf(msg, n, "Starfish Load refused the stream");
		return -1;
	}
	char hdr[1024];
	if (build_hdr(hdr, sizeof(hdr), o)) {
		if (A.set_hdr)
			LOG("setHdrInfo %s -> %d", hdr, A.set_hdr(ob, hdr) & 0xFF);
		else
			LOG("no setHdrInfo on this firmware: HDR metadata stays in the bitstream only");
	}
	obj = ob;
	loaded = 1;
	state_reset();
	frame_us = o->fps_milli ? 1000000000LL / o->fps_milli : 0;
	if (frame_us)
		corr_step_us = frame_us / 8;
	src_w = cur.width, src_h = cur.height;
	place();
	mode_b = audio;
	memset(&ast, 0, sizeof(ast));
	if (audio) {
		/* a segment as after a seek: the frames before the first one the app shows (decoded from the key frame before a
		 * resume position) are not shown, and the sound starts with it */
		a_fed_end_out = 0;
		seg_open(1, SEEK_SPLICE);
		seg.dec_max = pw_dec_max;
		seg.dec_released = pw_dec_n;
		if (pw_pts != INT64_MIN)
			b_due(pw_due, pw_pts);
	} else if (behind) {
		behind_wait();
	}
	behind = 0;
	pair_reset();
	return 0;
}

int sf_open(const struct avd_open *o, const char *window_id, char *msg, size_t n)
{
	if (sf_available(!window_id, msg, n))
		return -1;
	if (!sf_codec_ok(o->codec)) {
		snprintf(msg, n, "codec %s not reported by this TV", codec_name(o->codec));
		return -1;
	}
	sf_unload();
	use_acb = !window_id;
	/* Detect a refused registration before acknowledging a deferred audio pair. */
	if (use_acb && acb_start(getenv("APPID"), msg, n))
		return -1;
	snprintf(wid, sizeof(wid), "%s", window_id ? window_id : "");
	cur = *o;
	hidden = 0; /* not in state_reset(): the app can hide the view while the Load waits for the audio track */
	pair_reset();
	const char *off = getenv("ATLVDEC_SF_AUDIO");
	if ((o->flags & AVD_OPEN_AUDIO) && !(off && !strcmp(off, "0"))) {
		const char *e = getenv("ATLVDEC_SF_PAIR_MS");
		int ms = e && *e ? atoi(e) : PAIR_MS;
		pair_wait = 1;
		pair_deadline_ns = mono_ns() + ms * 1000000LL;
		a_attached = a_playing = 0;
		LOG("Mode B: the Load waits up to %d ms for the app's audio track", ms);
		snprintf(msg, n, "ok starfish ahead audio");
		return 0;
	}
	if (do_load(0, msg, n))
		return -1;
	snprintf(msg, n, "ok starfish ahead");
	return 0;
}

int sf_is_loaded(void)
{
	return loaded;
}

static int hdr_kind(uint32_t transfer) /* what setHdrInfo declares with the Load: HDR10, HLG or nothing */
{
	return transfer == 16 || transfer == 18 ? (int)transfer : 0;
}

/* the loaded pipeline takes this other size: within what its Load declared, at the same frame rate */
static int takes_size(const struct avd_open *o)
{
	const char *e = getenv("ATLVDEC_SF_RESIZE");
	return loaded && !use_acb && learnt.resize != 0 && !(e && !strcmp(e, "0")) && lim_load.w && o->width && o->height &&
	       src_w && src_h && o->width <= lim_load.w && o->height <= lim_load.h + 8 /* 1088 coded lines */ && o->fps_milli &&
	       cur.fps_milli && rate_class(o->fps_milli / 1000.0) == rate_class(cur.fps_milli / 1000.0);
}

int sf_same_stream(const struct avd_open *o)
{
	return (loaded || pair_wait) && o->codec == cur.codec && o->dolby_profile == cur.dolby_profile &&
	       hdr_kind(o->transfer) == hdr_kind(cur.transfer) &&
	       ((o->width == cur.width && o->height == cur.height && !rsz.on) || takes_size(o)) &&
	       o->drm_flags == cur.drm_flags && o->svp_version == cur.svp_version &&
	       !strcmp(o->drm_type, cur.drm_type);
}

static void kept_clear(void)
{
	for (int i = 0; i < kept.n; i++)
		free(kept.au[i].p);
	kept.n = kept.over = 0;
	kept.bytes = 0;
}

/* an AU of the new size that was fed: a fresh pipeline would need it again */
static void kept_put(const void *buf, uint32_t len, int64_t pts)
{
	if (kept.over)
		return;
	uint8_t *p = NULL;
	if (kept.n < KEEP_MAX_N && kept.bytes + len <= KEEP_MAX_BYTES) {
		if (kept.n == kept.cap) {
			struct kept *n = realloc(kept.au, (kept.cap + 128) * sizeof(*n));
			if (n)
				kept.au = n, kept.cap += 128;
		}
		if (kept.n < kept.cap)
			p = malloc(len ? len : 1);
	}
	if (!p) { /* too much: a fresh pipeline starts with the next key frame */
		kept_clear();
		kept.over = 1;
		return;
	}
	memcpy(p, buf, len);
	kept.au[kept.n++] = (struct kept){p, len, pts};
	kept.bytes += len;
}

int sf_kept(int i, const void **buf, uint32_t *len, int64_t *pts)
{
	if (i >= kept.n)
		return 0;
	*buf = kept.au[i].p, *len = kept.au[i].len, *pts = kept.au[i].pts;
	return 1;
}

static void resize_placed(int64_t out)
{
	if (rsz.on)
		rsz.from_out = out;
}

static void resize_shown(void)
{
	if (src_w == cur.width && src_h == cur.height)
		return;
	src_w = cur.width, src_h = cur.height;
	place();
}

/* sf_tick: the picture's place follows the clock into the new size, then a frame of it must be presented */
static void resize_tick(int64_t now)
{
	if (!rsz.on)
		return;
	int64_t dt = rsz.last_ns ? now - rsz.last_ns : 0, pos = pos_out_us(now);
	rsz.last_ns = now;
	if (rsz.from_out == INT64_MIN)
		return;
	if (pos >= rsz.from_out)
		resize_shown();
	pthread_mutex_lock(&mu);
	int64_t last = fr_last_out_us;
	int error = ev_error;
	pthread_mutex_unlock(&mu);
	if (last >= rsz.from_out) {
		rsz.on = 0;
		kept_clear();
		resize_shown();
		LOG("the new size %ux%u is shown (from %.3f s of the timeline on)", cur.width, cur.height, rsz.from_out / 1e6);
		if (learnt.resize != 1) {
			learnt.resize = 1;
			learn_save();
		}
		return;
	}
	if (playing && pos > rsz.from_out && fed_max_out_us > pos)
		rsz.ran_ns += dt;
	if (error || rsz.ran_ns > RESIZE_WAIT_NS) {
		LOG("the pipeline %s with the new size %ux%u: a fresh one shows it, now and from now on",
		    error ? "reported an error" : "shows nothing", cur.width, cur.height);
		rsz.on = 0;
		rsz.failed = 1;
		learnt.resize = 0;
		learn_save();
	}
}

int sf_resize_failed(void)
{
	return rsz.failed;
}

void sf_reuse(const struct avd_open *o)
{
	int resized = o->width != src_w || o->height != src_h;
	if (pair_wait || !resized) {
		LOG("new stream on the loaded pipeline: timeline spliced");
		sf_hold();
		cur.width = o->width, cur.height = o->height; /* back to the size shown, before the other one was */
		return;
	}
	LOG("new size on the loaded pipeline: %ux%u after %ux%u", o->width, o->height, src_w, src_h);
	sf_hold();
	cur = *o;
	int64_t f = 1000000000LL / o->fps_milli; /* 23.976 after 24 */
	if (f != frame_us) {
		frame_us = f;
		corr_step_us = f / 8;
	}
	rsz.on = 1;
	rsz.from_out = INT64_MIN;
	rsz.ran_ns = rsz.last_ns = 0;
	if (mode_b && a_attached && a_base_out >= 0)
		a_refeed(playing ? pos_out_us(mono_ns()) : hold_k_us);
	pthread_mutex_lock(&mu);
	ev_error = 0;
	pthread_mutex_unlock(&mu);
}

static int feed_au(const void *buf, uint32_t len, int64_t pts_us);

int sf_feed(const void *buf, uint32_t len, int64_t pts_us)
{
	int rc = feed_au(buf, len, pts_us);
	if (!rc && rsz.on)
		kept_put(buf, len, pts_us);
	return rc;
}

static int feed_au(const void *buf, uint32_t len, int64_t pts_us)
{
	if (!loaded)
		return pair_wait ? 1 : -1; /* Mode B: waits in atlvdec's queue for the Load */
	if (mode_b)
		return b_feed(buf, len, pts_us);
	if (post_seek) {
		if (mono_ns() - post_seek_ns < POST_SEEK_WAIT_NS)
			return 1; /* waits in atlvdec's queue for the app's first shown frame (sf_due) */
		post_seek = 0;
		LOG("after the seek: no frame shown within %.0f s, the timeline is spliced as it comes", POST_SEEK_WAIT_NS / 1e9);
	}
	int64_t out = map_pts(pts_us), gate = pts_us == gate_pts && gate_us < out ? gate_us : out;
	if (playing && vlead_us() > 0 && gate - pos_out_us(mono_ns()) > vlead_us()) {
		st.lead++; /* far enough ahead: it waits in atlvdec's queue (what the pipeline holds plays out after a seek) */
		return 1;
	}
	const char *s = feed_es(buf, len, out, 1);
	if (s && strstr(s, "BufferFull")) {
		st.full++;
		return 1;
	}
	if (s && strstr(s, "Ok")) {
		st.feeds++;
		if (out > fed_max_out_us)
			fed_max_out_us = out;
		if (++feeds_total <= 3)
			LOG("Feed #%lu: %u bytes, pts %.3f s -> %.3f s", feeds_total, len, pts_us / 1e6, out / 1e6);
		return 0;
	}
	if (++st.errors <= 10)
		LOG("Feed reply \"%.80s\"", s ? s : "(null)");
	return -1;
}

/* Play so that the frame at timeline `out` lands on `due` (the clock is held at hold_k_us) */
static void plan_play(int64_t due, int64_t out, int64_t now)
{
	int64_t t = due - (out - hold_k_us) * 1000;
	if (t <= now + 2000000) {
		do_play(now, "due now");
		int64_t late = now - t; /* this frame comes that much after its due time: pull the timeline in. By more than
		                         * LATE_RESYNC_NS that took 20 s: sf_due catches up as after a seek instead */
		if (late > DEADBAND_NS && (late <= LATE_RESYNC_NS || !catchup_on())) {
			corr_left_us -= late / 1000;
			corr_until_pts = INT64_MAX;
		}
	} else if (!play_at_ns) {
		play_at_ns = t;
	}
}

void sf_flush(void);

void sf_due(int64_t due, int64_t pts)
{
	if (!loaded) {
		if (pair_wait)
			pair_due(due, pts);
		return;
	}
	if (mode_b) {
		b_due(due, pts);
		return;
	}
	int64_t now = mono_ns(), out = ring_find(pts);
	if (out == INT64_MIN)
		out = pts + shift_us;
	if (!cur.fps_milli && last_due_pts != INT64_MIN && pts > last_due_pts && pts - last_due_pts < 200000) {
		int64_t d = pts - last_due_pts; /* no frame rate from the app: the spacing of released frames */
		frame_us = frame_us ? (frame_us * 7 + d) / 8 : d;
		corr_step_us = frame_us / 8 > 500 ? frame_us / 8 : 500;
	}
	last_due_pts = pts;
	st.dues++;
	if (post_seek && !due) {
		seek_dropped++; /* decoded only (before the seek target): its AU waits, it will not be shown */
		return;
	}
	int64_t sync = getenv("ATLVDEC_SF_SYNC_MS") ? atoll(getenv("ATLVDEC_SF_SYNC_MS")) * 1000000LL : 0;
	if (post_seek) {
		/* the first frame the app shows after the seek: the new content starts here, at its due time if what the
		 * pipeline still holds allows, else right after that */
		int64_t d = due + sync, want = playing ? (d - clock_c_ns()) / 1000 : 0, base;
		if (playing) {
			int64_t floor_us = pos_out_us(now) + FEED_LEAD_US, after = fed_max_out_us + SPLICE_GAP_US;
			base = want > floor_us ? want : floor_us;
			if (after > base)
				base = after;
		} else {
			base = (fed_max_out_us > hold_k_us ? fed_max_out_us : hold_k_us) + SPLICE_GAP_US;
		}
		post_seek = 0;
		splice_pending = realign = 0;
		hold_at_us = 0;
		corr_left_us = corr_until_pts = 0;
		corr_fast = 0;
		err_n = 0;
		have_shift = 1;
		shift_us = base - pts;
		seek_first_pts = pts;
		out = base;
		resize_placed(base);
		LOG("after the seek: %lu frames before the first shown one decoded only; it goes to %.3f s%s (%+.1f ms off its due time)",
		    seek_dropped, base / 1e6, playing ? "" : ", the clock starts on its due time", playing ? (base - want) / 1e3 : 0.0);
	}
	rel_pts = pts, rel_out = out, rel_ns = now;
	if (!due)
		return; /* not rendered (the app was late): the pipeline shows it anyway */
	due += sync;
	if (!playing) {
		plan_play(due, out, now);
		return;
	}
	int64_t err = clock_c_ns() + out * 1000 - due; /* > 0: the pipeline shows this frame after its due time */
	st.timed++;
	st.err_abs_sum += err < 0 ? -err : err;
	if ((err < 0 ? -err : err) > st.err_max)
		st.err_max = err < 0 ? -err : err;
	if (realign) { /* first due time after a seek: new content early -> hold until it is due; late -> catch up */
		realign = 0;
		hold_at_us = 0;
		err_n = 0;
		LOG("after the seek: new content %+.1f ms off its due time", err / 1e6);
		if (err < -DEADBAND_NS) {
			do_pause(now, "new content is early");
			plan_play(due, out, now);
		} else if (err > DEADBAND_NS) {
			corr_left_us = -err / 1000;
			corr_until_pts = INT64_MAX;
		}
		return;
	}
	if (pts < corr_until_pts)
		return; /* fed before the last correction took effect: says nothing about it */
	err_f_ns = err_n ? err_f_ns + (err - err_f_ns) / 8 : err;
	err_n++;
	if (err_n >= 8 && err_f_ns > LATE_RESYNC_NS && now - last_catchup_ns > LATE_RESYNC_GAP_NS &&
	    catchup_on()) {
		last_catchup_ns = now;
		st.resyncs++;
		LOG("video %.1f s behind the app: catching up as after a seek", err_f_ns / 1e9);
		sf_flush();
		return;
	}
	if (env_on("ATLVDEC_SF_DEBUG"))
		LOG("due pts %.3f s: error %+.1f ms (filtered %+.1f)", pts / 1e6, err / 1e6, err_f_ns / 1e6);
	if (err_f_ns < -RESYNC_NS && clock_samples() >= 2) { /* far ahead of the app (it stalled without stopping): hold and restart in step */
		st.resyncs++;
		do_pause(now, "video ahead of the app");
		plan_play(due, out, now);
		err_n = 0;
		return;
	}
	if (err_n >= 8 && clock_samples() >= 2 && !corr_left_us && pts >= corr_until_pts && (err_f_ns > DEADBAND_NS || err_f_ns < -DEADBAND_NS)) {
		corr_left_us = -err_f_ns / 1000;
		corr_until_pts = INT64_MAX; /* set when the correction is fed through */
		st.corrections++;
		err_n = 0;
		/* the same direction again and again is drift: feed its rate in continuously (bounded to 0.5 %) */
		if (!drift_n)
			drift_t0_ns = now;
		drift_sum_us += corr_left_us;
		if (++drift_n >= 3 && now - drift_t0_ns > 3000000000LL) {
			drift = (double)drift_sum_us * 1000.0 / (double)(now - drift_t0_ns) + drift;
			drift = drift > 0.005 ? 0.005 : drift < -0.005 ? -0.005 : drift;
			drift_n = 0;
			drift_sum_us = 0;
			LOG("clock drift: %+.0f ppm", drift * 1e6);
		}
	}
}

/* seek: the clock keeps running (what the pipeline holds plays out; the app is rebuffering meanwhile), the new
 * content is spliced after it, and the first due time aligns it (sf_due) */
void sf_flush(void)
{
	pair_reset();
	if (!loaded)
		return;
	if (mode_b) {
		b_flush(seek_how());
		return;
	}
	resize_again(0);
	splice_pending = 1;
	realign = playing;
	post_seek = 1;
	post_seek_ns = mono_ns();
	seek_first_pts = INT64_MIN;
	seek_dropped = 0;
	hold_at_us = 0;
	play_at_ns = 0;
	acb_play_pending = 0;
	ring_n = ring_i = 0; /* pts after a seek may repeat old ones */
	head_pts = head_out = INT64_MIN;
	corr_left_us = 0;
	corr_fast = 0;
	corr_until_pts = 0;
	err_n = 0;
	rel_ns = 0;
	last_due_pts = INT64_MIN;
}

/* the app closed or replaced its codec (atlvdec lingers, a new one may take the pipeline over): Mode B flushes
 * nothing, the sound may play on */
void sf_hold(void)
{
	resize_again(1);
	if (!loaded || !mode_b) {
		sf_flush();
		return;
	}
	pair_reset();
	b_flush(SEEK_SPLICE);
}

void sf_end_of_stream(void)
{
	if (loaded)
		LOG("pushEOS -> %d", A.push_eos(obj) & 0xFF);
}

static void stats(int64_t now, int force)
{
	if (!force && now - st.last_ns < 10000000000LL)
		return;
	long long disp, drop, fr;
	pthread_mutex_lock(&mu);
	disp = ev_displayed, drop = ev_dropped, fr = ev_frameready;
	ev_displayed = ev_dropped = ev_frameready = 0;
	pthread_mutex_unlock(&mu);
	LOG("%.0f s: %lu feeds (%lu BufferFull, %lu held ahead, %lu errors), %lu dues, sync error avg %.1f max %.1f ms, %lu corrections, %lu holds, "
	    "%lu resyncs; sink %lld displayed %lld dropped, %lld FRAMEREADY; frame %.1f ms",
	    (now - st.last_ns) / 1e9, st.feeds, st.full, st.lead, st.errors, st.dues, st.timed ? st.err_abs_sum / 1e6 / st.timed : 0.0,
	    st.err_max / 1e6, st.corrections, st.holds, st.resyncs, disp, drop, fr, frame_us / 1e3);
	if (mode_b) {
		long long pt = A.playtime ? (long long)A.playtime(obj) : -1;
		LOG("audio: %lu feeds (%lu BufferFull, %lu late, %lu errors, %lu dropped), %.0f-%.0f ms ahead of the clock, %d pieces "
		    "queued, ran out %lu times (%.0f ms waited); clock %.3f s, getCurrentPlaytime %lld; track %s, generation %u at %.3f s, played %.3f s",
		    ast.feeds, ast.full, ast.late, ast.errors, ast.dropped, ast.lead_min / 1e3, ast.lead_max / 1e3, aq_n, ast.starved,
		    ast.starved_us / 1e3,
		    pos_out_us(now) / 1e6, pt, a_attached ? (a_playing ? "playing" : "paused") : "none", a_gen, a_base_out / 1e6,
		    a_base_out >= 0 ? (pos_out_us(now) - a_base_out) / 1e6 : 0.0);
		memset(&ast, 0, sizeof(ast));
	}
	st.feeds = st.full = st.errors = st.dues = st.timed = st.corrections = st.holds = st.resyncs = st.lead = 0;
	st.err_abs_sum = st.err_max = 0;
	st.last_ns = now;
}

/* the first video on webOS 3 (caps.h): given up when the pipeline reports an error or has not loaded TRIAL_LOAD_NS after
 * the first AU, although it was offered enough of them; it works when it played for TRIAL_PLAY_NS */
#define TRIAL_LOAD_NS 8000000000LL
#define TRIAL_PLAY_NS 10000000000LL
static void trial_tick(int64_t now, int completed)
{
	if (!caps_trial_runs() || !offered)
		return;
	pthread_mutex_lock(&mu);
	int error = ev_error, shown = ev_first_frame;
	pthread_mutex_unlock(&mu);
	const char *e = getenv("ATLVDEC_TRIAL_MS"); /* tests: both times */
	int64_t t = now - offered_ns, ms = e ? atoll(e) * 1000000LL : 0;
	if (error || (!completed && offered >= 15 && t > (ms ? ms : TRIAL_LOAD_NS))) {
		LOG("%s", error ? "the pipeline reported an error" : "the pipeline does not load");
		caps_trial(TRIAL_FAILED);
		load_failed = 1;
	} else if (completed && shown && taken >= 100 && t > (ms ? ms : TRIAL_PLAY_NS)) {
		caps_trial(TRIAL_PASSED);
	}
}

void sf_tick(void)
{
	if (pair_wait && mono_ns() >= pair_deadline_ns) {
		char m[160];
		pair_wait = 0;
		LOG("Mode B: no audio track came: video only (the app's sound stays on ALSA)");
		if ((load_failed = !!do_load(0, m, sizeof(m))))
			LOG("Load failed: %s", m);
	}
	if (!loaded)
		return;
	int64_t now = mono_ns();
	if (play_at_ns && now >= play_at_ns)
		do_play(now, "scheduled");
	if (playing && hold_at_us && pos_out_us(now) >= hold_at_us) {
		hold_at_us = 0;
		realign = 0; /* the first due time after the seek starts the clock (plan_play) */
		do_pause(now, "seek: the frames from before it are shown");
	}
	pthread_mutex_lock(&mu);
	int lc = ev_load_completed;
	char *video = ev_video, *audio = ev_audio;
	ev_video = ev_audio = NULL;
	pthread_mutex_unlock(&mu);
	if (use_acb) {
		trial_tick(now, lc);
		acb_update(lc, video, audio);
		free(video);
		free(audio);
		if (lc && acb_play_pending)
			do_play(mono_ns(), "ACB sink ready");
	} else if (lc && playing && !replayed) { /* a Play before loadCompleted is queued; issued once more after it (kit) */
		replayed = 1;
		LOG("Play after loadCompleted -> %d", A.play(obj) & 0xFF);
	}
	resize_tick(now);
	if (mode_b) {
		b_tick(now);
		lone_tick(now);
	} else if (playing && rel_ns && !realign) { /* the app stopped releasing: hold before the pipeline runs past its last frame */
		int64_t fu = frame_us ? frame_us : 33367, pos = pos_out_us(now);
		int64_t quiet = 5 * fu * 1000 / 2 > 100000000LL ? 5 * fu * 1000 / 2 : 100000000LL;
		if (pos > rel_out + fu && now - rel_ns > quiet)
			do_pause(now, "the app stopped releasing frames");
	}
	stats(now, 0);
}

int sf_wait_ms(void)
{
	if (pair_wait) {
		int64_t w = (pair_deadline_ns - mono_ns()) / 1000000;
		return w < 0 ? 0 : w > 20 ? 20 : (int)w;
	}
	if (!loaded)
		return -1;
	if (mode_b && (aq_n || playing))
		return 10;
	if (play_at_ns) {
		int64_t w = (play_at_ns - mono_ns()) / 1000000;
		return w < 0 ? 0 : w > 20 ? 20 : (int)w;
	}
	return playing || acb_play_pending ? 20 : 200;
}

void sf_area(int x, int y, int w, int h)
{
	if (w <= 0 || h <= 0) {
		if (!hidden)
			avd_region_off();
		hidden = 1;
		return;
	}
	hidden = 0;
	area[0] = x, area[1] = y, area[2] = w, area[3] = h;
	place();
}

int sf_area_now(int a[4])
{
	memcpy(a, area, sizeof(area));
	return !hidden;
}

void sf_unload(void)
{
	kept_clear();
	memset(&rsz, 0, sizeof(rsz));
	pair_wait = load_failed = 0;
	pair_reset();
	if (a_attached || aq_n) {
		a_attached = a_playing = 0;
		while (aq_n)
			aq_pop();
	}
	if (!loaded) {
		vm_cleanup();
		close_plane();
		mode_b = 0;
		aclock_publish();
		return;
	}
	stats(mono_ns(), 1);
	loaded = 0;
	playing = 0;
	ssguard_state(0);
	play_at_ns = 0;
	int64_t t = mono_ns();
	int rc = A.unload(obj) & 0xFF;
	/* the destructor gives the decoders back (a Load after an Unload without it waited forever on webOS 6.5.3),
	 * and runs only after UnloadCompleted */
	struct timespec dl;
	clock_gettime(CLOCK_REALTIME, &dl);
	dl.tv_sec += 3;
	pthread_mutex_lock(&mu);
	while (!ev_unload_completed)
		if (pthread_cond_timedwait(&cv, &mu, &dl) == ETIMEDOUT)
			break;
	int done = ev_unload_completed;
	ev_epoch = 0; /* later callbacks are dropped */
	pthread_mutex_unlock(&mu);
	close_plane();
	if (done)
		A.dtor(obj);
	vm_cleanup(); /* the LG pipeline is gone: heap state rebuilt for it can be released */
	caps_trial(TRIAL_CLOSED);
	LOG("Unload -> %d, %s (%.1f ms)", rc, done ? "destroyed" : "no UnloadCompleted: object kept", (mono_ns() - t) / 1e6);
	obj = NULL; /* the block itself is never freed */
	mode_b = 0;
	aclock_publish();
}
