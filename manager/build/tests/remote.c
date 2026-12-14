/* Run from manager/xdgshim with -I. and main.c compiled separately using -Dmain=shim_main. */
#include "xdgshim.h"
#include <assert.h>
#include <sys/socket.h>
#include <unistd.h>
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
	puts("remote routing and keyboard FIFO OK");
}
