/* Run from manager/xdgshim with -I. and main.c compiled separately using -Dmain=shim_main. */
#include "xdgshim.h"
#include <assert.h>
#include <sys/socket.h>
#include <stdlib.h>
#include <unistd.h>
static void hold(const char *text)
{
	FILE *f = fopen(cfg.hold_path, "w");
	assert(f && fputs(text, f) >= 0 && fclose(f) == 0);
}
/* webOS tells the window that it is hidden */
static void hidden(int fd)
{
	uint32_t m[3] = {77, 12u << 16 | WL_WEBOS_SHELL_SURFACE_STATE_CHANGED, WL_WEBOS_SHELL_SURFACE_STATE_MINIMIZED};
	assert(write(fd, m, sizeof m) == sizeof m);
	assert(pump(&srv, &cli, 0) >= 0);
}
/* a web page of the app in front (webOS 3) is not Home */
static void web_page(void)
{
	int s[2], c[2];
	uint32_t m[8];
	char path[] = "/tmp/holdXXXXXX";
	assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, s) == 0 && socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, c) == 0);
	close(mkstemp(path));
	cfg.hold_path = path;
	cfg.home_close = 5;
	srv.fd = s[0];
	cli.fd = c[0];
	home.obj = 77;
	settype(77, T_XTOP);
	hold("hold\n");
	home.since = now_s() - 100;
	home_check();
	assert(now_s() - home.since < 1 && read(s[1], m, sizeof m) < 0 && read(c[1], m, sizeof m) < 0);
	hold("raise\n");
	home_check();
	assert(read(s[1], m, sizeof m) == 12 && m[0] == 77 && (m[1] & 0xffff) == WL_WEBOS_SHELL_SURFACE_SET_STATE && m[2] == WL_WEBOS_SHELL_SURFACE_STATE_FULLSCREEN);
	home_check();
	assert(read(s[1], m, sizeof m) < 0);
	hidden(s[1]); /* the page came late, over the window that was just back */
	home_check();
	assert(read(s[1], m, sizeof m) == 12 && read(c[1], m, sizeof m) < 0);
	unlink(path);
	home.since = now_s() - 100;
	home_check();
	assert(read(c[1], m, sizeof m) == 8 && m[0] == 77 && (m[1] & 0xffff) == XDG_TOPLEVEL_CLOSE && home.closed_at > 0);
}
int main(void)
{
	ptr.mouse = 0;
	assert(remote_code(813) == 165 && remote_code(814) == 163);
	assert(dpad_key(1198, 1) && dpad_key(1199, 1));
	assert(dpad_key(KEY_EXIT, 1) && dpad_key(KEY_HOMEPAGE, 1));
	for (unsigned i = 0; i < 2; ++i) {
		assert(!dpad_key(KEY_RED, i));
		assert(!dpad_key(KEY_CHANNELUP, i));
		assert(!dpad_key(KEY_PAGEDOWN, i));
		assert(!dpad_key(KEY_LEFT, i));
	}
	dpad_fallback("red");
	assert(ptr.mouse && dpad_key(KEY_RIGHT, 1) && dpad_active());
	assert(dpad_key(KEY_RED, 1) && dpad_key(KEY_RED, 1) && dpad_key(KEY_RED, 0));
	assert(!ptr.mouse && !dpad_active());
	/* Input commands can arrive either side of the Wayland enable. */
	int f[2], peer[2];
	assert(pipe(f) == 0 && socketpair(AF_UNIX, SOCK_STREAM, 0, peer) == 0);
	ime.ti_fifo = f[0];
	srv.fd = peer[0];
	ime.ti_id = ime.tm_id = 23;
	ime.ti_seat = 2;
	wl.main_surf = 42;
	assert(write(f[1], "ime show\n", 9) == 9);
	ti_fifo_read();
	assert(!ime.tm_shown);
	ti_request(T_TI, 23, ZWP_TEXT_INPUT_V3_ENABLE, NULL);
	ti_request(T_TI, 23, ZWP_TEXT_INPUT_V3_COMMIT, NULL);
	assert(ime.tm_shown && ime.tm_active);
	assert(write(f[1], "ime hide\n", 9) == 9);
	ti_fifo_read();
	assert(!ime.tm_shown && !ime.tm_active && !ime.tm_id);
	ime.tmf_obj = 12;
	wl.spare[wl.nspare++] = 25;
	assert(write(f[1], "ime show\n", 9) == 9);
	ti_fifo_read();
	assert(ime.tm_shown && ime.tm_id == 25);
	web_page();
	puts("remote routing, keyboard FIFO and web pages OK");
}
