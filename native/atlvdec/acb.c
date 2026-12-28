/* SPDX-License-Identifier: GPL-3.0-or-later */
/* webOS 3 and 4 have Starfish but no wl_webos_foreign exported window. ACB connects
 * the player's media ID to the TV's video sink. Keep this dependency optional
 * even on 4.x and never pass the NDL v2 ABI to an NDL v1 library.
 *
 * ABI: webosbrew/webos-userland, AcbAPI.h and StarfishMediaAPIs.h.
 * Ordering: webosbrew/samples, media/smp/acb. */
#include <dlfcn.h>
#include <stdbool.h>
#include <stdio.h>

#include "acb.h"
#include "caps.h"

void avd_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#define LOG(...) avd_log("starfish: ACB " __VA_ARGS__)

enum { MSE = 10, MAIN_SINK = 0, FOREGROUND = 1 };
enum { UNLOADED, LOADED, PLAYING };
typedef void (*notify_fn)(long, long, long, long, long, const char *);
static struct {
	const char *(*media_id)(void *);
	long (*create)(void);
	bool (*initialize)(long, int, const char *, notify_fn);
	bool (*set_id)(long, const char *);
	bool (*sink)(long, int);
	int (*state)(long, int, int, long *);
	int (*window)(long, long, long, long, long, bool, long *);
	int (*video)(long, const char *, long *);
	int (*audio)(long, const char *, long *);
	int (*finalize)(long);
	void (*destroy)(long);
} api;

static long id, task;
static int state;

int acb_probe(void *player, char *why, size_t n)
{
	static int tried;
	static const char *missing;
	if (!tried) {
		tried = 1;
		api.media_id = dlsym(player, "_ZN17StarfishMediaAPIs10getMediaIDEv");
		if (!api.media_id) {
			missing = "Starfish getMediaID";
			goto out;
		}
		void *h = dlopen("libAcbAPI.so.1", RTLD_NOW | RTLD_LOCAL);
		if (!h) {
			missing = "libAcbAPI.so.1";
			goto out;
		}
#define REQUIRE(member, symbol) do {                         \
		api.member = dlsym(h, "AcbAPI_" #symbol);       \
		if (!api.member) {                              \
			missing = "AcbAPI_" #symbol;              \
			goto out;                                 \
		}                                               \
	} while (0)
		REQUIRE(create, create);
		REQUIRE(initialize, initialize);
		REQUIRE(set_id, setMediaId);
		REQUIRE(sink, setSinkType);
		REQUIRE(state, setState);
		REQUIRE(window, setDisplayWindow);
		REQUIRE(video, setMediaVideoData);
		REQUIRE(finalize, finalize);
		REQUIRE(destroy, destroy);
#undef REQUIRE
		api.audio = dlsym(h, "AcbAPI_setMediaAudioData");
		LOG("video plane available");
	}
out:
	if (missing)
		return snprintf(why, n, "video on webOS 3 and 4 needs %s", missing), -1;
	return 0;
}

static void notify(long client, long request, long event, long app, long play, const char *reply)
{
	(void)reply;
	LOG("client %ld task %ld event %ld app %ld play %ld", client, request, event, app, play);
}

int acb_start(const char *app, char *why, size_t n)
{
	if (id)
		return 0;
	if (!app || !*app)
		return snprintf(why, n, "ACB needs APPID"), -1;
	id = api.create();
	if (!id)
		return snprintf(why, n, "ACB create failed"), -1;
	if (!api.initialize(id, MSE, app, notify)) {
		api.destroy(id);
		id = 0;
		return snprintf(why, n, "ACB initialize failed"), -1;
	}
	return 0;
}

int acb_bind(void *player, char *why, size_t n)
{
	const char *media = api.media_id(player);
	if (!media || !*media || !api.set_id(id, media))
		return snprintf(why, n, "ACB could not bind Starfish media ID"), -1;
	return 0;
}

void acb_place(const int area[4])
{
	bool full = !area[0] && !area[1] && area[2] == 1920 && area[3] == 1080;
	int a[4];
	/* places count in the TV's menu layer. On models where it is smaller than 1920x1080 LG makes them 1.5 times
	 * bigger, whatever its size (1366x768 there): they are for 1280x720. */
	int small = !full && caps.osd_w > 0 && caps.osd_w < 1920;
	for (int i = 0; i < 4; i++)
		a[i] = small ? area[i] * 2 / 3 : area[i];
	int rc = api.window(id, a[0], a[1], a[2], a[3], full, &task);
	LOG("display %d,%d %dx%d%s -> %d", a[0], a[1], a[2], a[3], small ? " (of 1280x720)" : "", rc);
}

static void set_state(int next)
{
	int rc = api.state(id, FOREGROUND, next, &task);
	LOG("state %d -> %d", next, rc);
	state = next;
}

void acb_update(int loaded, const char *video, const char *audio)
{
	if (video)
		LOG("video info -> %d", api.video(id, video, &task));
	if (audio && api.audio)
		LOG("audio info -> %d", api.audio(id, audio, &task));
	/* Connecting before LOADCOMPLETED times out in videosinkmanager on 4.x.
	 * A Play request can arrive on either side of this event. */
	if (loaded && state == UNLOADED) {
		if (!api.sink(id, MAIN_SINK))
			LOG("main sink request failed");
		set_state(LOADED);
	}
}

int acb_loaded(void)
{
	return state != UNLOADED;
}

void acb_playing(void)
{
	if (state == LOADED)
		set_state(PLAYING);
}

void acb_stop(void)
{
	if (!id)
		return;
	if (state != UNLOADED)
		set_state(UNLOADED);
	api.finalize(id);
	api.destroy(id);
	id = task = 0;
}
