/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * caps.c: what this TV can decode, for ATL's MediaCodecList (ATL reads the JSON written here; ATL_HWDEC_CAPS).
 *
 * Probed once per helper start; the file also carries the firmware it was made on, so ATL can trust a file from an
 * earlier start of the same firmware before this start has finished probing. Sources, cheapest first:
 *   - the webOS release: /var/run/nyx/os_info.json ("webos_release"), else /etc/os-release VERSION_ID;
 *   - the SoC family: /etc/prefs/properties/machineName;
 *   - the jail: on k3lp/k5lp TVs (2019, Realtek) the dev-mode jail can lack /dev/rtkmem, and LG's media pipeline
 *     then hangs or crashes in Load (ss4s utils/jail_check.c, plyn known-issues.md); Homebrew Channel 0.8+ repairs
 *     the jail. Hardware video is refused there instead of crashing the app;
 *   - libNDL_directmedia's API: v1 (webOS 3.9-4.x) and v2 (webOS 5+) share symbol names with different signatures,
 *     and v2's NDL_DirectMediaLoad on a webOS 4 TV killed the process (hotaru-webos STATUS.md). atlvdec speaks v2
 *     only, so NDL is used only on webOS 5+ with v2's entry points present;
 *   - the TV's own flags through luna (com.webos.service.config/getConfigs, as LG's webOSTV.js deviceInfo() and
 *     Kodi's WebOSTVPlatformConfig read them): tv.model.supportHDR (HDR10/HLG), tv.config.supportDolbyHDRContents
 *     (Dolby Vision), tv.model.edidType containing "dts" (DTS), tv.config.supportDolbyTVATMOS, tv.hw.panelResolution,
 *     tv.hw.ddrSize and tv.model.osdResolution (width << 12 | height). Asked in the background (luna-send-pub can take seconds); kept from the earlier file of the
 *     same firmware.
 * The per-codec decoder limits come from the Starfish probe (sf.c, smp::util::getMaxVideoResolution).
 *
 * Env: ATLVDEC_CAPS=<file> (written; no file, no probe of the TV's flags), ATLVDEC_LUNA=<command> (the getConfigs
 * call, tests; 0 = do not ask), ATLVDEC_SYSROOT=<dir> (prefix for the files above, tests). */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "caps.h"
#include "proto.h"
#include "sf.h"

void avd_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#define LOG(...) avd_log("caps: " __VA_ARGS__)

struct avd_caps caps = {.jail_ok = 1, .tv_known = 0, .hdr10 = -1, .dolby_vision = -1, .dts = -1, .atmos = -1, .uhd = -1};

static pthread_mutex_t cmu = PTHREAD_MUTEX_INITIALIZER;
static const char *last_backend = "";

static const char *sysroot(void)
{
	const char *r = getenv("ATLVDEC_SYSROOT");
	return r ? r : "";
}

static int read_file(const char *path, char *buf, size_t n)
{
	char p[512];
	snprintf(p, sizeof(p), "%s%s", sysroot(), path);
	FILE *f = fopen(p, "r");
	if (!f)
		return -1;
	size_t k = fread(buf, 1, n - 1, f);
	fclose(f);
	buf[k] = 0;
	return (int)k;
}

/* the value after "key": in a flat JSON text (string without quotes, or the literal); 0 = found */
static int json_val(const char *js, const char *key, char *out, size_t n)
{
	char k[96];
	snprintf(k, sizeof(k), "\"%s\"", key);
	const char *p = strstr(js, k);
	if (!p)
		return -1;
	p += strlen(k);
	while (*p == ' ' || *p == '\t' || *p == ':')
		p++;
	size_t i = 0;
	if (*p == '"') {
		for (p++; *p && *p != '"' && i + 1 < n; p++)
			out[i++] = *p == '\\' && p[1] ? *++p : *p;
	} else {
		for (; *p && !strchr(",}] \t\r\n", *p) && i + 1 < n; p++)
			out[i++] = *p;
	}
	out[i] = 0;
	return 0;
}

static int json_bool(const char *js, const char *key)
{
	char v[16];
	if (json_val(js, key, v, sizeof(v)))
		return -1;
	return !strcmp(v, "true") || !strcmp(v, "1");
}

static void probe_files(void)
{
	char b[4096], v[64];
	if (read_file("/var/run/nyx/os_info.json", b, sizeof(b)) > 0 &&
	    (!json_val(b, "webos_release", v, sizeof(v)) || !json_val(b, "webos_version", v, sizeof(v))) && *v)
		snprintf(caps.fw, sizeof(caps.fw), "%s", v);
	if (!caps.fw[0] && read_file("/etc/os-release", b, sizeof(b)) > 0) {
		const char *p = strstr(b, "VERSION_ID=");
		if (p) {
			p += 11;
			if (*p == '"' || *p == '\'')
				p++;
			size_t i = 0;
			while (p[i] && !strchr("\"'\r\n", p[i]) && i + 1 < sizeof(caps.fw))
				caps.fw[i] = p[i], i++;
			caps.fw[i] = 0;
		}
	}
	caps.webos = atoi(caps.fw);
	if (read_file("/etc/prefs/properties/machineName", b, sizeof(b)) > 0) {
		b[strcspn(b, " \r\n")] = 0;
		snprintf(caps.machine, sizeof(caps.machine), "%s", b);
	}
	if (!strncmp(caps.machine, "k3lp", 4) || !strncmp(caps.machine, "k5lp", 4)) {
		char p[512];
		snprintf(p, sizeof(p), "%s/dev/rtkmem", sysroot());
		caps.jail_ok = access(p, R_OK) == 0;
	}
}

static void probe_ndl(void)
{
#ifdef NDL_STUB
	void *h = dlopen(NULL, RTLD_NOW);
#else
	const char *lib = getenv("ATL_NDL_LIB");
	void *h = dlopen(lib && *lib ? lib : "libNDL_directmedia.so.1", RTLD_NOW | RTLD_GLOBAL);
#endif
	if (!h) {
		caps.ndl = 0;
		return;
	}
	if (dlsym(h, "NDL_DirectMediaLoad"))
		caps.ndl = 2;
	else if (dlsym(h, "NDL_DirectVideoOpen") || dlsym(h, "NDL_DirectVideoPlay"))
		caps.ndl = 1;
	/* an unknown release (no nyx file, no os-release) keeps the behaviour before this check */
	caps.ndl_v2_ok = caps.ndl == 2 && (caps.webos == 0 || caps.webos >= 5) && caps.jail_ok;
}

static double ddr_mb(const char *s)
{
	char *e;
	double v = strtod(s, &e);
	if (e == s)
		return 0;
	return *e == 'G' || *e == 'g' ? v * 1024 : *e == 'K' || *e == 'k' ? v / 1024 : v;
}

/* the TV's flags from a getConfigs reply (or the "tv" block of an earlier caps file) */
static int parse_tv(const char *js, int from_luna)
{
	if (from_luna && json_bool(js, "returnValue") != 1)
		return -1;
	char v[96];
	pthread_mutex_lock(&cmu);
	caps.hdr10 = json_bool(js, from_luna ? "tv.model.supportHDR" : "hdr10");
	caps.dolby_vision = json_bool(js, from_luna ? "tv.config.supportDolbyHDRContents" : "dolbyVision");
	caps.atmos = json_bool(js, from_luna ? "tv.config.supportDolbyTVATMOS" : "atmos");
	if (!json_val(js, from_luna ? "tv.model.edidType" : "edid", v, sizeof(v)))
		snprintf(caps.edid, sizeof(caps.edid), "%s", v);
	caps.dts = from_luna ? (caps.edid[0] ? strcasestr(caps.edid, "dts") != NULL : -1) : json_bool(js, "dts");
	if (!json_val(js, from_luna ? "tv.hw.panelResolution" : "panel", v, sizeof(v)))
		snprintf(caps.panel, sizeof(caps.panel), "%s", v);
	caps.uhd = caps.panel[0] ? !strcmp(caps.panel, "UD") || !strcmp(caps.panel, "8K") : -1;
	if (!json_val(js, from_luna ? "tv.hw.ddrSize" : "ddrMB", v, sizeof(v)))
		caps.ddr_mb = (int)ddr_mb(v);
	if (!json_val(js, from_luna ? "tv.model.osdResolution" : "osdW", v, sizeof(v)))
		caps.osd_w = from_luna ? atoi(v) >> 12 : atoi(v);
	caps.tv_known = 1;
	pthread_mutex_unlock(&cmu);
	return 0;
}

static const char *luna_cmd(void)
{
	const char *c = getenv("ATLVDEC_LUNA");
	if (c)
		return *c && strcmp(c, "0") ? c : NULL;
	return "luna-send-pub -n 1 -w 4000 luna://com.webos.service.config/getConfigs "
	       "'{\"configNames\":[\"tv.model.supportHDR\",\"tv.config.supportDolbyHDRContents\",\"tv.config.supportDolbyTVATMOS\","
	       "\"tv.model.edidType\",\"tv.hw.panelResolution\",\"tv.hw.ddrSize\",\"tv.model.osdResolution\"]}' 2>/dev/null";
}

static void *ask_tv(void *arg)
{
	(void)arg;
	const char *cmd = luna_cmd();
	FILE *p = cmd ? popen(cmd, "r") : NULL;
	if (!p)
		return NULL;
	char b[8192];
	size_t k = fread(b, 1, sizeof(b) - 1, p);
	b[k] = 0;
	int rc = pclose(p);
	if (parse_tv(b, 1)) {
		LOG("the TV's flags: no answer from getConfigs (exit %d, %.120s)", rc, k ? b : "nothing");
		return NULL;
	}
	LOG("the TV's flags: HDR10 %d, Dolby Vision %d, DTS %d (%s), Atmos %d, panel %s, %d MB, menu layer %d", caps.hdr10,
	    caps.dolby_vision, caps.dts, caps.edid, caps.atmos, caps.panel, caps.ddr_mb, caps.osd_w);
	caps_write(NULL);
	return NULL;
}

enum { NO_TRIAL, TRIAL_OPEN, TRIAL_RUNS };
static int trial, trial_fails, player_off; /* player_off: failed in this process, whatever is still allowed */
static char trial_stamp[96];
#define TRIAL_FAILS 2

/* "<failures in a row, -1 once passed> <firmware, this helper's size and time>" beside ATLVDEC_CAPS */
static const char *trial_file(void)
{
	static char p[512];
	const char *f = getenv("ATLVDEC_CAPS");
	if (!f || !*f)
		return NULL;
	snprintf(p, sizeof(p), "%s.player", f);
	return p;
}

static void trial_write(int fails)
{
	const char *f = trial_file();
	if (!f)
		return;
	if (!fails) {
		unlink(f);
		return;
	}
	FILE *o = fopen(f, "w");
	if (!o || fprintf(o, "%d %s\n", fails, trial_stamp) < 0 || fflush(o) || fsync(fileno(o))) /* the TV may hang next */
		LOG("cannot write %s", f);
	if (o)
		fclose(o);
}

static void trial_read(void)
{
	const char *f = trial_file(), *always = getenv("ATLVDEC_LEGACY_ACB");
	if (caps.webos != 3 || (always && !strcmp(always, "1")))
		return;
	struct stat st = {0};
	stat("/proc/self/exe", &st);
	snprintf(trial_stamp, sizeof(trial_stamp), "%s %lld %lld", caps.fw, (long long)st.st_size, (long long)st.st_mtime);
	trial = TRIAL_OPEN;
	char b[160] = "";
	FILE *o = f ? fopen(f, "r") : NULL;
	if (o) {
		if (!fgets(b, sizeof(b), o))
			b[0] = 0;
		fclose(o);
	}
	b[strcspn(b, "\n")] = 0;
	char *s = strchr(b, ' ');
	if (!s || strcmp(s + 1, trial_stamp))
		return;
	trial_fails = atoi(b);
	if (trial_fails < 0)
		trial = NO_TRIAL, trial_fails = 0;
	else if (trial_fails >= TRIAL_FAILS)
		LOG("LG's player failed %d times on this TV: video in software", trial_fails);
}

int caps_trial_runs(void)
{
	return trial == TRIAL_RUNS;
}

int caps_player_ok(void)
{
	return !player_off && trial_fails < TRIAL_FAILS;
}

void caps_trial(int step)
{
	if (trial == NO_TRIAL || (step != TRIAL_START && trial != TRIAL_RUNS))
		return;
	if (step == TRIAL_START) {
		trial = TRIAL_RUNS;
		trial_write(trial_fails + 1);
		return;
	}
	if (step == TRIAL_FAILED) {
		trial_fails++;
		player_off = 1;
		LOG("LG's player failed (%d of %d): video in software from now on", trial_fails, TRIAL_FAILS);
	}
	trial = step == TRIAL_PASSED ? NO_TRIAL : TRIAL_OPEN;
	if (step == TRIAL_PASSED)
		LOG("LG's player works on this TV");
	trial_write(step == TRIAL_PASSED ? -1 : trial_fails);
}

void caps_probe(void)
{
	probe_files();
	probe_ndl();
	trial_read();
	const char *f = getenv("ATLVDEC_CAPS");
	char old[8192] = "", fw[32] = "";
	if (f && *f) {
		FILE *o = fopen(f, "r");
		if (o) {
			size_t k = fread(old, 1, sizeof(old) - 1, o);
			old[k] = 0;
			fclose(o);
		}
	}
	/* the TV's flags of an earlier start on this firmware */
	const char *tv = strstr(old, "\"tv\":");
	if (tv && !json_val(old, "fw", fw, sizeof(fw)) && !strcmp(fw, caps.fw) && json_bool(tv, "known") == 1)
		parse_tv(tv, 0);
	LOG("webOS %s (%d), SoC %s, jail %s, NDL API %d%s, TV flags %s", caps.fw[0] ? caps.fw : "?", caps.webos,
	    caps.machine[0] ? caps.machine : "?", caps.jail_ok ? "ok" : "lacks /dev/rtkmem: hardware video off", caps.ndl,
	    caps.ndl == 2 && !caps.ndl_v2_ok ? " (not used: webOS older than 5)" : "", caps.tv_known ? "from the last start" : "asked");
	int no_osd = tv && !strstr(tv, "\"osdW\":"); /* a file from before it was asked */
	if ((!caps.tv_known || no_osd) && f && *f) {
		pthread_t t;
		pthread_attr_t a;
		pthread_attr_init(&a);
		pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
		pthread_create(&t, &a, ask_tv, NULL);
		pthread_attr_destroy(&a);
	}
}

static int tri(char *o, size_t n, const char *k, int v)
{
	return v < 0 ? 0 : snprintf(o, n, ",\"%s\":%s", k, v ? "true" : "false");
}

void caps_write(const char *backend)
{
	const char *f = getenv("ATLVDEC_CAPS");
	if (!f || !*f)
		return;
	pthread_mutex_lock(&cmu);
	if (backend)
		last_backend = backend;
	static const struct {
		uint32_t c;
		const char *n;
	} cs[] = {{AVD_CODEC_H264, "h264"}, {AVD_CODEC_HEVC, "hevc"}, {AVD_CODEC_VP9, "vp9"}, {AVD_CODEC_AV1, "av1"}, {AVD_CODEC_VP8, "vp8"}};
	char js[4096], *p = js;
	size_t n = sizeof(js);
#define PUT(...)                                     \
	do {                                             \
		int k_ = snprintf(p, n, __VA_ARGS__);        \
		if (k_ > 0 && (size_t)k_ < n)                \
			p += k_, n -= k_;                        \
	} while (0)
	PUT("{\"v\":1,\"fw\":\"%s\",\"webos\":%d,\"machine\":\"%s\",\"jail\":%s,\"backend\":\"%s\",\"ndl\":%d,\"ndlV2\":%s,"
	    "\"setHdrInfo\":%s,\"video\":{",
	    caps.fw, caps.webos, caps.machine, caps.jail_ok ? "true" : "false", caps.jail_ok ? last_backend : "none", caps.ndl,
	    caps.ndl_v2_ok ? "true" : "false", sf_has_hdr() ? "true" : "false");
	int first = 1;
	for (unsigned i = 0; i < sizeof(cs) / sizeof(cs[0]); i++) {
		int w, h, fps;
		if (!caps.jail_ok || strcmp(last_backend, "starfish") || !sf_limit(cs[i].c, &w, &h, &fps))
			continue;
		PUT("%s\"%s\":{\"w\":%d,\"h\":%d,\"fps\":%d}", first ? "" : ",", cs[i].n, w, h, fps);
		first = 0;
	}
	/* NDL v2 (no Starfish): H.264 and HEVC at the sizes ATL has always declared */
	if (first && caps.jail_ok && !strcmp(last_backend, "ndl"))
		PUT("\"h264\":{\"w\":1920,\"h\":1080,\"fps\":60},\"hevc\":{\"w\":1920,\"h\":1080,\"fps\":60}");
	PUT("}");
	/* DRM secure-pipeline support is only advertised for platform combinations that were actually
	 * tested with a secure provider. An unknown or untested TV must not make a provider wrap video
	 * in SVP metadata it cannot consume. svpVersion is the metadata format of that CDM. */
	if (caps.jail_ok && !strcmp(last_backend, "starfish")) {
		static const struct {
			const char *fw, *machine, *type;
			int svp;
		} tested[] = {
			{"4.10.2", "m16p3", "WIDEVINE_MODULAR", 30},
			{"4.10.2", "m16p3", "PLAYREADY", 30},
		};
		const char *types[4];
		int ntypes = 0, svp = 0;
		for (unsigned i = 0; i < sizeof(tested) / sizeof(tested[0]); i++) {
			if (strcmp(caps.fw, tested[i].fw) || strcmp(caps.machine, tested[i].machine))
				continue;
			if (!svp)
				svp = tested[i].svp;
			if (svp == tested[i].svp && ntypes < (int)(sizeof(types) / sizeof(types[0])))
				types[ntypes++] = tested[i].type;
		}
		if (ntypes) {
			PUT(",\"drm\":{\"securePipeline\":true,\"types\":[");
			for (int i = 0; i < ntypes; i++)
				PUT("%s\"%s\"", i ? "," : "", types[i]);
			PUT("],\"svpVersion\":%d}", svp);
		}
	}
	PUT(",\"tv\":{\"known\":%s", caps.tv_known ? "true" : "false");
	char t[64];
	if (tri(t, sizeof(t), "hdr10", caps.hdr10))
		PUT("%s", t);
	if (tri(t, sizeof(t), "dolbyVision", caps.dolby_vision))
		PUT("%s", t);
	if (tri(t, sizeof(t), "dts", caps.dts))
		PUT("%s", t);
	if (tri(t, sizeof(t), "atmos", caps.atmos))
		PUT("%s", t);
	if (tri(t, sizeof(t), "uhd", caps.uhd))
		PUT("%s", t);
	if (caps.panel[0])
		PUT(",\"panel\":\"%s\"", caps.panel);
	if (caps.edid[0]) {
		char e[96];
		size_t k = 0;
		for (const char *s = caps.edid; *s && k + 2 < sizeof(e); s++)
			if (*s != '"' && *s != '\\' && (unsigned char)*s >= 0x20)
				e[k++] = *s;
		e[k] = 0;
		PUT(",\"edid\":\"%s\"", e);
	}
	if (caps.ddr_mb)
		PUT(",\"ddrMB\":%d", caps.ddr_mb);
	if (caps.tv_known)
		PUT(",\"osdW\":%d", caps.osd_w);
	PUT("}}\n");
#undef PUT
	pthread_mutex_unlock(&cmu);
	char tmp[512];
	snprintf(tmp, sizeof(tmp), "%s.%d.tmp", f, (int)getpid());
	FILE *o = fopen(tmp, "w");
	int bad = !o || fputs(js, o) < 0;
	if (o && fclose(o))
		bad = 1;
	if (bad) {
		LOG("cannot write %s", tmp);
		unlink(tmp);
		return;
	}
	if (rename(tmp, f))
		unlink(tmp);
}
