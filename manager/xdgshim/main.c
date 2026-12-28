/* main.c: settings, the listening socket and one proxy process per client (xdgshim.h describes the shim). */

#include "xdgshim.h"

struct config cfg = {.w = 1920, .h = 1080, .dim_floor = 0x70, .soft_cursor = 1, .hover = 1, .text_input = 1};

int main(int argc, char **argv)
{
	wl.webos_ver = 1;
	wl.serial = 1;
	wl.synth_serial = 0x7f000000;
	const char *rt = getenv("XDG_RUNTIME_DIR");
	const char *real = getenv("XDGSHIM_TARGET");
	int once = argc > 1 && !strcmp(argv[1], "-1");
	if (once) {
		argv++;
		argc--;
	}
	const char *name = argc > 1 ? argv[1] : "wayland-atl";
	char lpath[108], tpath[108];
	cfg.debug = getenv("XDGSHIM_DEBUG") != NULL;
	cfg.import_path = getenv("XDGSHIM_IMPORT") && *getenv("XDGSHIM_IMPORT") ? getenv("XDGSHIM_IMPORT") : NULL;
	cfg.group_name = getenv("XDGSHIM_GROUP") && *getenv("XDGSHIM_GROUP") ? getenv("XDGSHIM_GROUP") : NULL;
	cfg.shown_path = getenv("XDGSHIM_SHOWN") && *getenv("XDGSHIM_SHOWN") ? getenv("XDGSHIM_SHOWN") : NULL;
	if (cfg.shown_path) unlink(cfg.shown_path); /* a stale marker of the last run */
	cfg.hold_path = getenv("XDGSHIM_HOLD") && *getenv("XDGSHIM_HOLD") ? getenv("XDGSHIM_HOLD") : NULL;
	if (cfg.hold_path) unlink(cfg.hold_path);
	cfg.export_path = getenv("XDGSHIM_EXPORT") && *getenv("XDGSHIM_EXPORT") ? getenv("XDGSHIM_EXPORT") : NULL;
	cfg.export_type = getenv("XDGSHIM_EXPORT_TYPE") ? atoi(getenv("XDGSHIM_EXPORT_TYPE")) : 0;
	cfg.no_unmute = getenv("XDGSHIM_NOUNMUTE") && !strcmp(getenv("XDGSHIM_NOUNMUTE"), "1");
	cfg.no_hole = getenv("XDGSHIM_NOHOLE") && !strcmp(getenv("XDGSHIM_NOHOLE"), "1");
	if (getenv("XDGSHIM_DIM")) cfg.dim_floor = (int)strtol(getenv("XDGSHIM_DIM"), NULL, 0);
	cfg.hole_rectmode = getenv("XDGSHIM_HOLE") && !strcmp(getenv("XDGSHIM_HOLE"), "rect");
	cfg.hole_clear = getenv("XDGSHIM_HOLE") && !strcmp(getenv("XDGSHIM_HOLE"), "clear");
	if (cfg.export_path) { /* a stale region file of a killed session (no CLOSE) opened the hole at the next start
		                */
		char rp[512];
		snprintf(rp, sizeof rp, "%s.region", cfg.export_path);
		if (unlink(rp) == 0) fprintf(stderr, "xdgshim: removed stale region file %s\n", rp);
	}
	if (cfg.export_path) unlink(cfg.export_path);
	cfg.no_opaque = getenv("XDGSHIM_NOOPAQUE") && !strcmp(getenv("XDGSHIM_NOOPAQUE"), "1");
	cfg.clear_all = getenv("XDGSHIM_CLEAR") && !strcmp(getenv("XDGSHIM_CLEAR"), "1");
	cfg.alpha_debug = getenv("XDGSHIM_ALPHA") && !strcmp(getenv("XDGSHIM_ALPHA"), "1");
	cfg.relay = getenv("XDGSHIM_RELAY");
	cfg.home_close =
	    getenv("XDGSHIM_HOME_CLOSE") && *getenv("XDGSHIM_HOME_CLOSE") ? atof(getenv("XDGSHIM_HOME_CLOSE")) : 3;
	cfg.no_subsurf = getenv("XDGSHIM_SUBSURF") && !strcmp(getenv("XDGSHIM_SUBSURF"), "0");
	cfg.no_ddm = getenv("XDGSHIM_NODDM") && !strcmp(getenv("XDGSHIM_NODDM"), "1");
	cfg.hover = !(getenv("XDGSHIM_HOVER") && !strcmp(getenv("XDGSHIM_HOVER"), "0"));
	cfg.text_input = !(getenv("XDGSHIM_TEXTINPUT") && !strcmp(getenv("XDGSHIM_TEXTINPUT"), "0"));
	cfg.soft_cursor = !(getenv("XDGSHIM_SOFTCURSOR") && !strcmp(getenv("XDGSHIM_SOFTCURSOR"), "0"));
	ptr.mouse = !(getenv("XDGSHIM_DPAD") && !strcmp(getenv("XDGSHIM_DPAD"), "keys"));
	cfg.appid = getenv("XDGSHIM_APPID") ? getenv("XDGSHIM_APPID") : "io.github.sarahahzub.webosatl.app";
	if (getenv("XDGSHIM_W")) cfg.w = atoi(getenv("XDGSHIM_W"));
	if (getenv("XDGSHIM_H")) cfg.h = atoi(getenv("XDGSHIM_H"));
	if (!rt) rt = "/tmp/xdg";
	if (name[0] == '/')
		snprintf(lpath, sizeof lpath, "%s", name);
	else
		snprintf(lpath, sizeof lpath, "%s/%s", rt, name);
	snprintf(tpath, sizeof tpath, "%s/%s", rt, real ? real : "wayland-0");
	signal(SIGCHLD, SIG_IGN);
	int l = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (l < 0) die("socket");
	struct sockaddr_un sa = {.sun_family = AF_UNIX};
	snprintf(sa.sun_path, sizeof sa.sun_path, "%s", lpath);
	unlink(lpath);
	if (bind(l, (void *)&sa, sizeof sa) < 0 || listen(l, 8) < 0) die("listen");
	chmod(lpath, 0777);
	fprintf(stderr, "xdgshim: %s -> %s (appId %s, %dx%d%s)\n", lpath, tpath, cfg.appid, cfg.w, cfg.h,
	        once ? ", single" : "");
	if (once) {
		connect_srv(tpath);
		int c;
		while ((c = accept4(l, NULL, NULL, SOCK_CLOEXEC)) < 0 && errno == EINTR);
		if (c < 0) die("accept");
		/* later connections (e.g. ATL's off-screen GdkDisplay for Bitmap rendering) are served by a
		   forked listener; only the first client's windows come from this (SAM-launched) process */
		pid_t lp = fork();
		if (lp == 0) {
			prctl(PR_SET_PDEATHSIG, SIGTERM);
			close(c);
			close(srv.fd);
			for (;;) {
				int c2 = accept4(l, NULL, NULL, SOCK_CLOEXEC);
				if (c2 < 0) {
					if (errno == EINTR) continue;
					_exit(0);
				}
				D("extra client\n");
				if (fork() == 0) {
					close(l);
					prctl(PR_SET_PDEATHSIG, SIGTERM);
					serve(c2, tpath);
				}
				close(c2);
			}
		}
		close(l);
		serve(c, NULL);
	}
	for (;;) {
		int c = accept4(l, NULL, NULL, SOCK_CLOEXEC);
		if (c < 0) {
			if (errno == EINTR) continue;
			die("accept");
		}
		if (fork() == 0) {
			close(l);
			serve(c, tpath);
		}
		close(c);
	}
}
