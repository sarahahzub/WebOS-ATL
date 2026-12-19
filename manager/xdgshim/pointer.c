/* pointer.c: D-pad mouse for a simple IR remote. XDGSHIM_DPAD=mouse (default) | keys. Arrows move a virtual pointer:
 * the shim sends wl_pointer enter/motion/button to the app itself and draws the arrow (cursor.c). One press = 24 px,
 * held = accelerating. OK = left button press/release (hold OK + arrows = drag / long-press). CH/Page and RED go to the
 * app first in focus mode. Unhandled CH/Page scrolls and unhandled RED toggles mouse <-> keys. Other keys pass through.
 * Apps that can't be drawn on (EGL) move the webOS cursor instead: /tmp/netinput.pointer.sock, or (the jailed
 * wrapper can't open it: EACCES) "move dx dy" lines to the XDGSHIM_RELAY FIFO that the root helper atld forwards. */

#include "xdgshim.h"

#define MIN_TAP 0.09 /* seconds an OK press lasts at least */

struct pointer_state ptr = {.mouse = 1, .x = 960 << 8, .y = 540 << 8, .ni_fd = -1, .relay_fd = -1};

static void ni_send(const char *txt);
static void ni_move(int dx, int dy);
static void ptr_ensure_enter(void);
static void vptr_move(int dx, int dy);
static void ptr_button(int down);
static void ptr_scroll(int dir);

static void ni_send(const char *txt)
{
	if (ptr.ni_fd < 0) {
		struct sockaddr_un sa = {.sun_family = AF_UNIX};
		strcpy(sa.sun_path, "/tmp/netinput.pointer.sock");
		ptr.ni_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
		if (connect(ptr.ni_fd, (void *)&sa, sizeof sa) < 0) {
			D("netinput connect failed: %s\n", strerror(errno));
			close(ptr.ni_fd);
			ptr.ni_fd = -1;
			return;
		}
	}
	uint32_t n = strlen(txt), be = htonl(n);
	if (send(ptr.ni_fd, &be, 4, MSG_NOSIGNAL) != 4 || send(ptr.ni_fd, txt, n, MSG_NOSIGNAL) != (ssize_t)n) {
		close(ptr.ni_fd);
		ptr.ni_fd = -1;
	}
}

static void ni_move(int dx, int dy)
{
	char b[96];
	if (cfg.relay) {
		if (ptr.relay_fd < 0) ptr.relay_fd = open(cfg.relay, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
		int n = snprintf(b, sizeof b, "move %d %d\n", dx, dy);
		if (ptr.relay_fd >= 0 && write(ptr.relay_fd, b, n) != n) {
			close(ptr.relay_fd);
			ptr.relay_fd = -1;
		}
		return;
	}
	snprintf(b, sizeof b, "type:move\ndx:%d\ndy:%d\ndown:0\n\n", dx, dy);
	ni_send(b);
}

static void ptr_ensure_enter(void)
{
	struct mb m;
	if (!ptr.obj || !wl.main_surf || ptr.in) return;
	mb_start(&m, ptr.obj, WL_POINTER_ENTER);
	mb_u(&m, wl.synth_serial++);
	mb_u(&m, wl.main_surf);
	mb_u(&m, ptr.x);
	mb_u(&m, ptr.y);
	mb_send(&m, &cli);
	ptr.in = 1;
}

static void vptr_move(int dx, int dy)
{
	struct mb m;
	int ox = (int)(ptr.x >> 8), oy = (int)(ptr.y >> 8);
	int x = ox + dx, y = oy + dy;
	x = x < 0 ? 0 : x >= cfg.w ? cfg.w - 1 : x;
	y = y < 0 ? 0 : y >= cfg.h ? cfg.h - 1 : y;
	ptr.x = (uint32_t)x << 8;
	ptr.y = (uint32_t)y << 8;
	ptr.last_dpad = now_s();
	if (ptr.obj && (cfg.hover || ptr.ok_down)) {
		if (!ptr.in)
			ptr_ensure_enter();
		else {
			mb_start(&m, ptr.obj, WL_POINTER_MOTION);
			mb_u(&m, now_ms());
			mb_u(&m, ptr.x);
			mb_u(&m, ptr.y);
			mb_send(&m, &cli);
		}
	}
	if (cfg.soft_cursor && sc.act && sc.act->mode != 2) {
		sc.visible = 1;
		sc_cursor_refresh();
	} else if (x != ox || y != oy)
		ni_move(x - ox, y - oy); /* EGL app: move the webOS cursor instead */
}

static void ptr_button(int down)
{
	struct mb m;
	if (!ptr.obj) return;
	ptr.last_dpad = now_s();
	if (down) {
		ptr.last_click = ptr.last_dpad;
		ptr.click_x = (int)(ptr.x >> 8);
		ptr.click_y = (int)(ptr.y >> 8);
		ti_click();
	} /* text input: a click opens the keyboard */
	if (!ptr.in && ptr.obj && wl.main_surf)
		ptr_ensure_enter(); /* enter exactly where the click happens */
	else if (down && !cfg.hover) {
		mb_start(&m, ptr.obj, WL_POINTER_MOTION);
		mb_u(&m, now_ms());
		mb_u(&m, ptr.x);
		mb_u(&m, ptr.y);
		mb_send(&m, &cli);
	}
	if (cfg.soft_cursor && sc.act && sc.act->mode != 2 && !sc.visible) {
		sc.visible = 1;
		sc_cursor_refresh();
	}
	mb_start(&m, ptr.obj, WL_POINTER_BUTTON);
	mb_u(&m, wl.synth_serial++);
	mb_u(&m, now_ms());
	mb_u(&m, BTN_LEFT);
	mb_u(&m, down);
	mb_send(&m, &cli);
	if (!down && !cfg.hover && wl.main_surf) { /* release: pointer leaves again */
		mb_start(&m, ptr.obj, WL_POINTER_LEAVE);
		mb_u(&m, wl.synth_serial++);
		mb_u(&m, wl.main_surf);
		mb_send(&m, &cli);
		ptr.in = 0;
	}
	D("dpad button %d at %u,%u\n", down, ptr.x >> 8, ptr.y >> 8);
}

static void ptr_scroll(int dir)
{
	struct mb m;
	if (!ptr.obj) return;
	ptr_ensure_enter();
	/* one press = 3 wheel notches (45 px in GTK terms); XDGSHIM_SCROLL=<notches> overrides */
	static int notches = -1;
	if (notches < 0) notches = getenv("XDGSHIM_SCROLL") ? atoi(getenv("XDGSHIM_SCROLL")) : 3;
	mb_start(&m, ptr.obj, WL_POINTER_AXIS);
	mb_u(&m, now_ms());
	mb_u(&m, WL_POINTER_AXIS_VERTICAL_SCROLL);
	mb_u(&m, (uint32_t)(dir * 15 * notches * 256));
	mb_send(&m, &cli);
	D("scroll %d x%d at %u,%u\n", dir, notches, ptr.x >> 8, ptr.y >> 8);
}

int dpad_active(void)
{
	return ptr.held[0] || ptr.held[1] || ptr.held[2] || ptr.held[3] || sc.dirty || ptr.ok_release_at > 0;
}

void dpad_tick(void)
{
	double t = now_s();
	if (sc.dirty) sc_cursor_refresh();
	if (ptr.ok_release_at > 0 && t >= ptr.ok_release_at) {
		ptr.ok_release_at = 0;
		ptr_button(0);
	}
	if (!(ptr.held[0] || ptr.held[1] || ptr.held[2] || ptr.held[3])) {
		ptr.last_tick = t;
		return;
	}
	if (t - ptr.last_tick < 0.016) return;
	ptr.last_tick = t;
	int d[2] = {0, 0};
	for (int i = 0; i < 4; i++)
		if (ptr.held[i]) {
			double h = t - ptr.held_since[i];
			if (h > 12) {
				ptr.held[i] = 0;
				continue;
			}
			int v = h < 0.5   ? 0
			        : h < 0.9 ? 8
			        : h < 1.6 ? 18
			                  : 30; /* held: accelerate after a key-repeat-like delay */
			d[i < 2 ? 1 : 0] += (i == 0 || i == 2) ? -v : v;
		}
	if (d[0] || d[1]) vptr_move(d[0], d[1]);
}

static int red_held;

void dpad_reset(void)
{
	red_held = 0;
	memset(ptr.held, 0, sizeof ptr.held);
	if (ptr.ok_down || ptr.ok_release_at > 0) ptr_button(0);
	ptr.ok_down = 0;
	ptr.ok_release_at = 0;
}

static void mouse_mode(int enabled)
{
	dpad_reset();
	ptr.mouse = enabled;
	D("dpad mode %s\n", ptr.mouse ? "mouse" : "keys");
	if (cfg.soft_cursor && sc.act && sc.act->mode == 1) {
		if (enabled)
			sc_wake(sc.act);
		else {
			sc.visible = 0;
			sc_cursor_refresh();
		}
	}
}

void dpad_fallback(const char *cmd)
{
	if (ptr.mouse) return;
	if (!strcmp(cmd, "red"))
		mouse_mode(1);
	else if (!strcmp(cmd, "up"))
		ptr_scroll(-1);
	else if (!strcmp(cmd, "down"))
		ptr_scroll(1);
}

/* Translate LG transport buttons before applying Linux's key range. */
uint32_t remote_code(uint32_t key)
{
	if (key == 813) return KEY_PREVIOUSSONG;
	if (key == 814) return KEY_NEXTSONG;
	return key;
}

/* returns 1 if the key was consumed */
int dpad_key(uint32_t key, uint32_t state)
{
	if (cfg.debug) fprintf(stderr, "xdgshim: key %u %s\n", key, state ? "down" : "up");
	if (key > KEY_MAX || key == KEY_EXIT || key == KEY_HOMEPAGE) return 1;
	if (key == KEY_RED && ptr.mouse) {
		if (state)
			red_held = 1;
		else if (red_held)
			mouse_mode(0);
		return 1;
	}
	if (!ptr.mouse) return 0;
	if (key == KEY_CHANNELUP || key == KEY_PAGEUP) {
		if (state) ptr_scroll(-1);
		return 1;
	}
	if (key == KEY_CHANNELDOWN || key == KEY_PAGEDOWN) {
		if (state) ptr_scroll(1);
		return 1;
	}
	int idx = key == KEY_UP ? 0 : key == KEY_DOWN ? 1 : key == KEY_LEFT ? 2 : key == KEY_RIGHT ? 3 : -1;
	if (idx >= 0) {
		if (state && !ptr.held[idx]) {
			ptr.held[idx] = 1;
			ptr.held_since[idx] = now_s();
			vptr_move(idx == 2   ? -24
			          : idx == 3 ? 24
			                     : 0,
			          idx == 0   ? -24
			          : idx == 1 ? 24
			                     : 0); /* one press = 24 px */
		}
		if (!state) ptr.held[idx] = 0;
		return 1;
	}
	if (key == KEY_ENTER || key == KEY_OK || key == KEY_KPENTER) {
		if (state && !ptr.ok_down) {
			if (ptr.ok_release_at > 0) ptr_button(0);
			ptr.ok_down = 1;
			ptr.ok_down_at = now_s();
			ptr.ok_release_at = 0;
			ptr_button(1);
		} else if (!state && ptr.ok_down) {
			ptr.ok_down = 0;
			double wait = ptr.ok_down_at + MIN_TAP - now_s();
			if (wait > 0)
				ptr.ok_release_at = now_s() + wait; /* release later, from dpad_tick */
			else
				ptr_button(0);
		}
		return 1;
	}
	return 0;
}
