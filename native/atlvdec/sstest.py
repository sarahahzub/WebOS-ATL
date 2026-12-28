#!/usr/bin/env python3
"""ssguard.c against a TV service made here (libhelpers.so.2): a refused registration is tried again, and the screen
saver is refused in a short stop of the video but not after it. Needs gcc, no TV."""
import os
import subprocess
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SERVICE = r"""
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <stdio.h>
typedef struct { int (*cb)(void *, void *, void *); void *a, *b; int multiple, pub; unsigned long tok; } Ctx;
static Ctx *sub;
static int calls;
int HLunaServiceCall(const char *uri, const char *payload, Ctx *c)
{
	if (strstr(uri, "registerScreenSaverRequest")) {
		int no = ++calls <= atoi(getenv("REFUSE"));
		printf("register %s\n", no ? "refused" : "ok");
		sub = no ? NULL : c;
		c->cb(0, no ? "{\"returnValue\": false}" : "{\"returnValue\":true}", 0);
	} else
		printf("%s\n", strstr(payload, "\"ack\":false") ? "stay on" : "screen saver");
	fflush(stdout);
	return 0;
}
const char *HLunaServiceMessage(void *m) { return m; }
int HUnregisterServiceCallback(Ctx *c) { if (c == sub) sub = NULL; return 0; }
/* the guard sleeps between its turns: the TV asks then, once per file "ask" */
int usleep(useconds_t us)
{
	if (sub && !unlink("ask"))
		sub->cb(0, "{\"timestamp\":\"5\"}", 0);
	struct timespec t = {us / 1000000, us % 1000000 * 1000L};
	return nanosleep(&t, 0);
}
"""
MAIN = r"""
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "ssguard.h"
static void wait_ms(int ms) { struct timespec t = {ms / 1000, ms % 1000 * 1000000L}; nanosleep(&t, 0); }
static void ask(void) { fclose(fopen("ask", "w")); wait_ms(400); }
int main(void)
{
	ssguard_start("./v", "a.b");
	ssguard_state(1);
	wait_ms(atoi(getenv("REFUSE")) ? 8000 : 2000);
	ask();
	ssguard_state(0); /* a short stop */
	ask();
	ssguard_state(1);
	wait_ms(1200);
	ssguard_state(0); /* the end: the guard is gone after 3 s, nobody is asked */
	wait_ms(4500);
	ask();
	return 0;
}
"""

with tempfile.TemporaryDirectory() as d:
    for name, text in (("service.c", SERVICE), ("main.c", MAIN)):
        with open(os.path.join(d, name), "w") as f:
            f.write(text)
    subprocess.run(["gcc", "-shared", "-fPIC", "-o", "libhelpers.so.2", "service.c"], cwd=d, check=True)
    subprocess.run(["gcc", "-Wall", "-I", HERE, "-o", "guard", "main.c", os.path.join(HERE, "ssguard.c"), "-L.",
                    "-Wl,--no-as-needed", "-l:libhelpers.so.2", "-ldl"], cwd=d, check=True)
    for refuse, want in ((0, ["register ok", "stay on", "stay on"]),
                         (1, ["register refused", "register ok", "stay on", "stay on"])):
        if os.path.exists(os.path.join(d, "ask")):
            os.unlink(os.path.join(d, "ask"))
        r = subprocess.run(["./guard"], cwd=d, env=dict(os.environ, LD_LIBRARY_PATH=d, REFUSE=str(refuse)),
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60, universal_newlines=True)
        assert r.stdout.split("\n")[:-1] == want, "refused %d times: %s, not %s\n%s" % (refuse, r.stdout, want, r.stderr)
        assert "unregistered" in r.stderr, r.stderr
print("sstest: ok")
