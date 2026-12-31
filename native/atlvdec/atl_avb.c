/* tv32 Mode B (atl_avb.h): an AudioTrack's PCM goes to the hardware video helper (atlvdec), which feeds it into the
 * video's Starfish pipeline, and the track's position is read from that pipeline's clock. Picture and sound then come
 * from one clock, as on Android, where ATL had the app's clock (its ALSA/PulseAudio position) and the pipeline's,
 * kept together by corrections: 30-65 ms apart at 1080p60, and up to 500 ms on a busy TV.
 *
 * The position given to the app goes only forward and moves smoothly: the helper's clock comes from frame callbacks
 * (FRAMEREADY, about every 200 ms) and can step by a few ms when a better one arrives; ExoPlayer takes a position that
 * jumps for a broken audio timestamp ("Spurious audio timestamp") and resets its clock. Small steps are spread at up
 * to 10 % of the elapsed time, steps over 100 ms are taken at once.
 *
 * The protocol (native/atlvdec/proto.h) is repeated here; this file is also atlvdec's bench client (avbtest.py). */
#define _GNU_SOURCE
#include "ac3.h"
#include "atl_avb.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

struct avd_hdr {
	uint32_t type, len;
	int64_t pts_us;
};
struct avd_aopen {
	uint32_t rate, channels, encoding, flags;
};
struct avd_aclock {
	uint32_t seq, gen, state, pad;
	int64_t pos_us, zero_ns;
};
enum { AVD_AOPEN = 9, AVD_AFEED = 10, AVD_APLAY = 11, AVD_APAUSE = 12, AVD_AFLUSH = 13, AVD_RESULT = 16 };

#define SNAP_US 100000 /* clock steps larger than this are taken at once */

static pthread_mutex_t vlock = PTHREAD_MUTEX_INITIALIZER;
static int v_open;
static char v_sock[100]; /* the helper's socket: <sock>.a and <sock>.clock fit a sun_path */

void atl_avb_video(const char *sock, int on)
{
	pthread_mutex_lock(&vlock);
	if (on && strlen(sock) >= sizeof(v_sock)) {
		fprintf(stderr, "ATL_AVB: socket path too long: no Mode B\n");
	} else if (on) {
		v_open++;
		snprintf(v_sock, sizeof(v_sock), "%s", sock);
	} else if (v_open > 0) {
		v_open--;
	}
	pthread_mutex_unlock(&vlock);
}

int atl_avb_wanted(void)
{
	const char *e = getenv("ATL_AV_MODE");
	return e && (!strcmp(e, "B") || !strcmp(e, "b"));
}

struct atl_avb {
	pthread_mutex_t lock;
	int fd;
	int rate, ch, buffer_frames;
	int enc; /* 1 PCM 16-bit, 5 AC-3, 6 E-AC-3 (AudioFormat's numbers) */
	unsigned gen;
	const volatile struct avd_aclock *ck;
	long long written; /* frames since the last flush */
	int playing, broken;
	int64_t rep_us, rep_ns; /* the position last given (us of this generation) and when */
	int16_t *tmp;
	size_t tmp_n;
};

static int64_t mono_ns(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000000LL + t.tv_nsec;
}

static int send_all(int fd, const void *p, size_t n)
{
	const char *c = p;
	while (n) {
		ssize_t k = send(fd, c, n, MSG_NOSIGNAL);
		if (k < 0 && errno == EINTR)
			continue;
		if (k <= 0)
			return -1;
		c += k;
		n -= k;
	}
	return 0;
}

static int send_msg(struct atl_avb *a, uint32_t type, const void *payload, uint32_t len, int64_t pts)
{
	struct avd_hdr h = {type, len, pts};
	if (a->broken)
		return -1;
	if (send_all(a->fd, &h, sizeof(h)) || (len && send_all(a->fd, payload, len))) {
		a->broken = 1;
		fprintf(stderr, "ATL_AVB: the video helper is gone (%s)\n", strerror(errno));
		return -1;
	}
	return 0;
}

static int result(int fd, int timeout_ms, char *msg, size_t n)
{
	struct {
		struct avd_hdr h;
		int32_t status;
		char msg[60];
	} r;
	memset(&r, 0, sizeof(r));
	size_t got = 0;
	int64_t end = mono_ns() + timeout_ms * 1000000LL;
	while (got < sizeof(r)) {
		int left = (int)((end - mono_ns()) / 1000000);
		struct pollfd p = {fd, POLLIN, 0};
		if (left <= 0 || poll(&p, 1, left) <= 0)
			break;
		ssize_t k = read(fd, (char *)&r + got, sizeof(r) - got);
		if (k <= 0)
			break;
		got += k;
	}
	r.msg[sizeof(r.msg) - 1] = 0;
	snprintf(msg, n, "%s", got < sizeof(r) ? "no reply" : r.msg);
	return got < sizeof(r) || r.h.type != AVD_RESULT ? -1000 : r.status;
}

int atl_avb_video_open(void)
{
	pthread_mutex_lock(&vlock);
	int on = v_open;
	pthread_mutex_unlock(&vlock);
	return on > 0;
}

struct atl_avb *atl_avb_open(int rate, int channels, int buffer_frames)
{
	return atl_avb_open_enc(rate, channels, 1, buffer_frames);
}

struct atl_avb *atl_avb_open_enc(int rate, int channels, int encoding, int buffer_frames)
{
	char sock[100];
	if (!atl_avb_wanted() || rate <= 0)
		return NULL;
	if (encoding == 1 ? channels != 1 && channels != 2 : (encoding != 5 && encoding != 6) || channels < 1 || channels > 8)
		return NULL;
	pthread_mutex_lock(&vlock);
	int on = v_open;
	snprintf(sock, sizeof(sock), "%s", v_sock);
	pthread_mutex_unlock(&vlock);
	if (!on)
		return NULL; /* no hardware video that takes it: ALSA, as in Mode A */
	struct sockaddr_un sa = {.sun_family = AF_UNIX};
	snprintf(sa.sun_path, sizeof(sa.sun_path), "%s.a", sock);
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0 || connect(fd, (struct sockaddr *)&sa, sizeof(sa))) {
		fprintf(stderr, "ATL_AVB: %s not reachable (%s): the track stays on ALSA\n", sa.sun_path, strerror(errno));
		if (fd >= 0)
			close(fd);
		return NULL;
	}
	struct timeval tv = {3, 0}; /* a helper that stops reading: the track is broken, not the app's thread stuck */
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	struct {
		struct avd_hdr h;
		struct avd_aopen o;
	} m = {{AVD_AOPEN, sizeof(struct avd_aopen), 0}, {(uint32_t)rate, (uint32_t)channels, (uint32_t)encoding, 0}};
	char msg[64];
	unsigned gen = 0;
	/* the helper loads the pipeline now (with the audio): up to a few seconds on a busy TV */
	int st = send_all(fd, &m, sizeof(m)) ? -1000 : result(fd, 10000, msg, sizeof(msg));
	if (st != 0 || sscanf(msg, "ok gen %u", &gen) != 1) {
		fprintf(stderr, "ATL_AVB: the video's pipeline does not take this track (%s): it stays on ALSA\n",
		        st == -1000 ? "no reply" : msg);
		close(fd);
		return NULL;
	}
	char ckp[120];
	snprintf(ckp, sizeof(ckp), "%s.clock", sock);
	int cfd = open(ckp, O_RDONLY | O_CLOEXEC);
	void *ck = cfd < 0 ? MAP_FAILED : mmap(NULL, 4096, PROT_READ, MAP_SHARED, cfd, 0);
	if (cfd >= 0)
		close(cfd);
	if (ck == MAP_FAILED) {
		fprintf(stderr, "ATL_AVB: no clock in %s (%s): the track stays on ALSA\n", ckp, strerror(errno));
		close(fd);
		return NULL;
	}
	struct atl_avb *a = calloc(1, sizeof(*a));
	pthread_mutex_init(&a->lock, NULL);
	a->fd = fd;
	a->rate = rate;
	a->ch = channels;
	a->enc = encoding;
	a->gen = gen;
	a->ck = ck;
	/* the app's buffer, at least ATL_AUDIO_BUFFER_MS (1000) as on ALSA: a TV short of memory stalls the app's threads */
	const char *ms_env = getenv("ATL_AUDIO_BUFFER_MS");
	long ms = ms_env ? strtol(ms_env, NULL, 10) : 1000;
	long floor_frames = ms > 0 ? (long)((long long)rate * ms / 1000) : 0;
	a->buffer_frames = buffer_frames > floor_frames ? buffer_frames : (int)floor_frames;
	fprintf(stderr, "ATL_AVB: audio track (%s, %d Hz, %d channels, buffer %d ms) goes into the video's pipeline (%s)\n",
	        encoding == 5 ? "AC-3" : encoding == 6 ? "E-AC-3" : "PCM", rate, channels, (int)((long long)a->buffer_frames * 1000 / rate), msg);
	return a;
}

static int read_clock(const volatile struct avd_aclock *k, uint32_t *gen, uint32_t *state, int64_t *pos, int64_t *zero)
{
	for (int i = 0; i < 1000; i++) {
		uint32_t s1 = __atomic_load_n(&k->seq, __ATOMIC_ACQUIRE);
		if (s1 & 1)
			continue;
		*gen = k->gen;
		*state = k->state;
		*pos = k->pos_us;
		*zero = k->zero_ns;
		__atomic_thread_fence(__ATOMIC_ACQUIRE);
		if (__atomic_load_n(&k->seq, __ATOMIC_RELAXED) == s1)
			return 0;
	}
	return -1;
}

/* the position (us of this generation) to give the app now; lock held */
static int64_t position_us(struct atl_avb *a, int64_t now)
{
	uint32_t gen = 0, state = 0;
	int64_t pos = 0, zero = 0, target = 0;
	int running = 0;
	if (!read_clock(a->ck, &gen, &state, &pos, &zero) && gen == a->gen) { /* else: nothing of this generation played */
		if (state == 1)
			target = (now - zero) / 1000, running = 1;
		else
			target = pos;
	}
	if (target < 0)
		target = 0;
	int64_t rep = target;
	/* before this generation's audio plays: 0, not a guess. Its first position is the clock's own, not crept up to from
	 * 0: ExoPlayer takes its audio timestamp the moment the position first moves and runs on the system clock from it
	 * for 10 s, so a start that lagged (the pipeline's clock starts up to ~200 ms ahead of where it was held after a
	 * seek) kept its whole clock that far behind, and atlvdec moved the picture onto it */
	if (running && a->playing && a->rep_ns && a->rep_us > 0 && target > 0) {
		int64_t el = (now - a->rep_ns) / 1000, pred = a->rep_us + el, d = target - pred, lim = el / 10;
		if (d <= SNAP_US && d >= -SNAP_US)
			rep = pred + (d > lim ? lim : d < -lim ? -lim : d);
	}
	int64_t wr = a->written * 1000000 / a->rate;
	if (rep > wr)
		rep = wr; /* an underrun: the position waits for the audio, as on Android */
	if (rep < a->rep_us)
		rep = a->rep_us;
	a->rep_us = rep;
	a->rep_ns = now;
	return rep;
}

/* a helper that ended or started again stops the clock: with a full buffer nothing is sent any more, so no send fails */
static int gone(struct atl_avb *a)
{
	char c;
	if (!a->broken && !recv(a->fd, &c, 1, MSG_PEEK | MSG_DONTWAIT)) {
		a->broken = 1;
		fprintf(stderr, "ATL_AVB: the video helper is gone (closed)\n");
	}
	return a->broken;
}

static long delay_locked(struct atl_avb *a, int64_t now)
{
	long long played = position_us(a, now) * a->rate / 1000000;
	long long d = a->written - played;
	return d > 0 ? (long)d : 0;
}

long atl_avb_delay(struct atl_avb *a)
{
	pthread_mutex_lock(&a->lock);
	long d = delay_locked(a, mono_ns());
	pthread_mutex_unlock(&a->lock);
	return d;
}

int atl_avb_write(struct atl_avb *a, const int16_t *pcm, int frames, float volume, int nonblocking)
{
	int total = 0;
	pthread_mutex_lock(&a->lock);
	while (total < frames && !a->broken) {
		long room = a->buffer_frames - delay_locked(a, mono_ns());
		if (room <= 0) {
			if (gone(a) || nonblocking || !a->playing) /* a stopped track does not drain: what fits, as ALSA's start threshold */
				break;
			pthread_mutex_unlock(&a->lock);
			usleep(5000);
			pthread_mutex_lock(&a->lock);
			continue;
		}
		int n = frames - total < room ? frames - total : (int)room;
		const int16_t *src = pcm + (size_t)total * a->ch;
		size_t samples = (size_t)n * a->ch;
		if (volume != 1.f) {
			if (a->tmp_n < samples) {
				int16_t *t = realloc(a->tmp, samples * sizeof(int16_t));
				if (!t)
					break;
				a->tmp = t;
				a->tmp_n = samples;
			}
			for (size_t i = 0; i < samples; i++)
				a->tmp[i] = (int16_t)(src[i] * volume);
			src = a->tmp;
		}
		if (send_msg(a, AVD_AFEED, src, (uint32_t)(samples * sizeof(int16_t)), a->written * 1000000 / a->rate))
			break;
		a->written += n;
		total += n;
		if (nonblocking)
			break;
	}
	int broken = a->broken;
	pthread_mutex_unlock(&a->lock);
	return total ? total : broken ? -1 : 0;
}

/* AC-3 / E-AC-3: whole sync frames from data, as many as there is room for (all of them when blocking); bytes taken,
 * -1 when the helper is gone, -2 when data does not start with a whole frame. The position counts their samples. */
int atl_avb_write_encoded(struct atl_avb *a, const uint8_t *data, int len, int nonblocking)
{
	int done = 0;
	pthread_mutex_lock(&a->lock);
	while (done < len && !a->broken) {
		/* the run of whole frames that fits now */
		int run = 0;
		long long samples = 0;
		long room = a->buffer_frames - delay_locked(a, mono_ns());
		while (done + run < len) {
			uint32_t b, k;
			if (ac3_frame(data + done + run, (size_t)(len - done - run), &b, &k))
				break;
			if (k && samples + k > room && (samples || room < (long)k))
				break;
			run += (int)b;
			samples += k;
		}
		if (!run) {
			uint32_t b, k;
			if (ac3_frame(data + done, (size_t)(len - done), &b, &k)) {
				if (!done) {
					pthread_mutex_unlock(&a->lock);
					return -2;
				}
				break; /* a partial frame at the end: the caller sends it again with the rest */
			}
			if (gone(a) || nonblocking || !a->playing)
				break;
			pthread_mutex_unlock(&a->lock);
			usleep(5000);
			pthread_mutex_lock(&a->lock);
			continue;
		}
		if (send_msg(a, AVD_AFEED, data + done, (uint32_t)run, a->written * 1000000 / a->rate))
			break;
		a->written += samples;
		done += run;
		if (nonblocking)
			break;
	}
	int broken = a->broken;
	pthread_mutex_unlock(&a->lock);
	return done ? done : broken ? -1 : 0;
}

void atl_avb_play(struct atl_avb *a)
{
	pthread_mutex_lock(&a->lock);
	send_msg(a, AVD_APLAY, NULL, 0, 0);
	a->playing = 1;
	a->rep_ns = 0;
	pthread_mutex_unlock(&a->lock);
}

void atl_avb_pause(struct atl_avb *a)
{
	pthread_mutex_lock(&a->lock);
	send_msg(a, AVD_APAUSE, NULL, 0, 0);
	a->playing = 0;
	pthread_mutex_unlock(&a->lock);
}

void atl_avb_flush(struct atl_avb *a)
{
	pthread_mutex_lock(&a->lock);
	send_msg(a, AVD_AFLUSH, NULL, 0, 0);
	a->gen++;
	a->written = 0;
	a->rep_us = a->rep_ns = 0;
	pthread_mutex_unlock(&a->lock);
}

int atl_avb_broken(struct atl_avb *a)
{
	pthread_mutex_lock(&a->lock);
	int b = a->broken;
	pthread_mutex_unlock(&a->lock);
	return b;
}

long long atl_avb_written(struct atl_avb *a)
{
	pthread_mutex_lock(&a->lock);
	long long w = a->written;
	pthread_mutex_unlock(&a->lock);
	return w;
}

void atl_avb_close(struct atl_avb *a)
{
	if (!a)
		return;
	close(a->fd);
	munmap((void *)a->ck, 4096);
	free(a->tmp);
	pthread_mutex_destroy(&a->lock);
	free(a);
}
