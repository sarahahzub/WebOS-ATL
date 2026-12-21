/* SPDX-License-Identifier: GPL-3.0-or-later */
/* capstest.py loads this as libAcbAPI.so.1 so the production symbol probe runs. */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#define TRACE(...) fprintf(stderr, "acb-stub " __VA_ARGS__)

long AcbAPI_create(void)
{
	TRACE("create\n");
	return 42;
}

bool AcbAPI_initialize(long id, int type, const char *app, void (*cb)(long, long, long, long, long, const char *))
{
	TRACE("initialize %ld %d %s\n", id, type, app);
	return cb && !getenv("ACBSTUB_NO_INIT");
}

bool AcbAPI_setMediaId(long id, const char *media)
{
	TRACE("bind %s\n", media);
	return !getenv("ACBSTUB_NO_BIND");
}

bool AcbAPI_setSinkType(long id, int sink)
{
	TRACE("sink %d\n", sink);
	return sink == 0;
}

int AcbAPI_setState(long id, int app, int play, long *task)
{
	TRACE("state %d %d\n", app, play);
	return 0;
}

int AcbAPI_setDisplayWindow(long id, long x, long y, long w, long h, bool full, long *task)
{
	TRACE("window %ld %ld %ld %ld %d\n", x, y, w, h, full);
	return 0;
}

int AcbAPI_setMediaVideoData(long id, const char *data, long *task)
{
	TRACE("video %s\n", data);
	return 0;
}

int AcbAPI_setMediaAudioData(long id, const char *data, long *task)
{
	TRACE("audio %s\n", data);
	return 0;
}

#ifndef ACBSTUB_INCOMPLETE
int AcbAPI_finalize(long id)
{
	TRACE("finalize\n");
	return 0;
}
#endif

void AcbAPI_destroy(long id)
{
	TRACE("destroy\n");
}
