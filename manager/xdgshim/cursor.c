/* cursor.c: the soft cursor. webOS hides its own cursor on every remote key and re-shows it at the screen centre, so
 * a compositor-drawn cursor can never follow D-pad steps. Instead the shim:
 *   - tracks the app's wl_shm pools/buffers (proxy.c),
 *   - on each commit of a toplevel copies the app's buffer into one of two shim-owned buffers (releasing the app's
 *     buffer straight away), draws an arrow into it, attaches that,
 *   - on cursor moves re-presents the last frame with the arrow moved (old pixels restored).
 * Every toplevel (main window, Compose dialogs / bottom sheets) has its own pair of buffers. The newest live toplevel
 * is "active": it gets the pointer focus and shows the arrow; when it closes the previous one takes over. Apps that
 * render with EGL/wl_drm (non-shm buffers) pass through unchanged and fall back to moving the webOS cursor
 * (netinput, pointer.c). The same frame copy carries the video hole (video_frame() in video.c).
 * The copies cost two frame buffers (16 MB at 1080p) per toplevel, so they exist only while needed: pointer mode, a
 * video hole, the 2 s after it closes. With XDGSHIM_HOLE=clear the video hole needs no copy (the hole is already
 * real), so the buffers are freed unless the arrow needs them. Otherwise frames pass straight through and the
 * buffers are freed; sc_wake() brings them back from the frame on screen.
 * XDGSHIM_SOFTCURSOR=0 disables all of this. */

#include "xdgshim.h"

struct cursor_state sc;

static const char *cur_art[17] = {"X           ", "XX          ", "XoX         ", "XooX        ", "XoooX       ",
                                  "XooooX      ", "XoooooX     ", "XooooooX    ", "XoooooooX   ", "XooooooooX  ",
                                  "XoooooXXXXX ", "XooXooX     ", "XoX XooX    ", "XX  XooX    ", "X    XooX   ",
                                  "     XooX   ", "      XX    "};

static struct scs *sc_topmost(void);
static void sc_draw(struct scs *s, uint8_t *base, struct backbuf *bk);
static void sc_restore(struct scs *s, uint8_t *base, struct backbuf *bk);
static int sc_setup(struct scs *s, uint32_t w, uint32_t h, uint32_t stride, uint32_t fmt);
static void sc_wait_free(struct scs *s, int i);
static void sc_present(struct scs *s, uint32_t app_bid, int release);
static int sc_needed(const struct scs *s);
static int buf_ok(uint32_t bid);
static void sc_free(struct scs *s);

struct scs *sc_find(uint32_t surf)
{
	if (!surf) return NULL;
	for (int i = 0; i < MAXSC; i++)
		if (sc.top[i].used && sc.top[i].surf == surf) return &sc.top[i];
	return NULL;
}

static struct scs *sc_topmost(void)
{
	struct scs *best = NULL;
	for (int i = 0; i < MAXSC; i++)
		if (sc.top[i].used && (!best || sc.top[i].seq > best->seq)) best = &sc.top[i];
	return best;
}

static void sc_draw(struct scs *s, uint8_t *base, struct backbuf *bk)
{
	int x0 = (int)(ptr.x >> 8), y0 = (int)(ptr.y >> 8);
	bk->cx = x0;
	bk->cy = y0;
	bk->cvalid = 1;
	for (int y = 0; y < CUR_H; y++) {
		int yy = y0 + y;
		if (yy < 0 || yy >= s->h) continue;
		uint32_t *row = (uint32_t *)(base + (size_t)yy * s->stride);
		for (int x = 0; x < CUR_W; x++) {
			int xx = x0 + x;
			if (xx < 0 || xx >= s->w) continue;
			bk->save[y * CUR_W + x] = row[xx];
			char c = cur_art[y / 2][x / 2];
			if (c == 'X')
				row[xx] = 0xFF000000u;
			else if (c == 'o')
				row[xx] = 0xFFFFFFFFu;
		}
	}
}

static void sc_restore(struct scs *s, uint8_t *base, struct backbuf *bk)
{
	for (int y = 0; y < CUR_H; y++) {
		int yy = bk->cy + y;
		if (yy < 0 || yy >= s->h) continue;
		uint32_t *row = (uint32_t *)(base + (size_t)yy * s->stride);
		for (int x = 0; x < CUR_W; x++) {
			int xx = bk->cx + x;
			if (xx < 0 || xx >= s->w) continue;
			row[xx] = bk->save[y * CUR_W + x];
		}
	}
}

/* two shim-owned buffers per toplevel: one memfd, a wl_shm_pool + 2 wl_buffers created on the
 * compositor connection with object ids harvested from the client's finished sync callbacks */
static int sc_setup(struct scs *s, uint32_t w, uint32_t h, uint32_t stride, uint32_t fmt)
{
	if (wl.nspare < 3 || !wl.shm_id) return 0;
	size_t one = (size_t)stride * h, total = one * 2;
	int fd = memfd_create("xdgshim", MFD_CLOEXEC);
	if (fd < 0 || ftruncate(fd, total) < 0) {
		if (fd >= 0) close(fd);
		return 0;
	}
	uint8_t *map = mmap(NULL, total, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (map == MAP_FAILED) {
		close(fd);
		return 0;
	}
	uint32_t pid = wl.spare[--wl.nspare];
	const uint32_t msg[4] = {wl.shm_id, (16u << 16) | WL_SHM_CREATE_POOL, pid, (uint32_t)total};
	memset(&wl.fdcarrier, 0, sizeof wl.fdcarrier);
	wl.fdcarrier.fds[0] = fd;
	wl.fdcarrier.nfds = 1;
	out(&srv, wl.fdcarrier.fds, wl.fdcarrier.nfds, msg, 16); /* wl_shm.create_pool(new id, fd, size); closes fd */
	wl.fdcarrier.nfds = 0;
	struct mb b;
	settype(pid, T_BACK); /* so its delete_id gives the id back */
	for (int i = 0; i < 2; i++) {
		s->back[i].id = wl.spare[--wl.nspare];
		s->back[i].map = map + one * i;
		s->back[i].busy = 0;
		s->back[i].cvalid = 0;
		settype(s->back[i].id, T_BACK);
		mb_start(&b, pid, WL_SHM_POOL_CREATE_BUFFER);
		mb_u(&b, s->back[i].id);
		mb_u(&b, (uint32_t)(one * i));
		mb_u(&b, w);
		mb_u(&b, h);
		mb_u(&b, stride);
		mb_u(&b, fmt);
		mb_send(&b, &srv);
	}
	mb_start(&b, pid, WL_SHM_POOL_DESTROY);
	mb_send(&b, &srv); /* the buffers stay valid */
	s->base = map;
	s->total = total;
	s->pool_id = pid;
	s->w = w;
	s->h = h;
	s->stride = stride;
	s->ready = 1;
	s->latest = -1;
	D("soft cursor buffers for wl_surface %u: %ux%u stride %u\n", s->surf, w, h, stride);
	return 1;
}

static void sc_wait_free(struct scs *s, int i)
{
	for (int n = 0; n < 60 && s->back[i].busy; n++) { /* up to ~300 ms for the compositor's release */
		struct pollfd p = {srv.fd, POLLIN, 0};
		if (poll(&p, 1, 5) > 0 && pump(&srv, &cli, 0) < 0) exit(0);
	}
	s->back[i].busy = 0;
}

/* app_bid != 0: new frame from that app buffer (release: hand it back to the app now; 0 when the compositor holds it
 * and releases it itself); 0: re-present the last frame (arrow moved) */
static void sc_present(struct scs *s, uint32_t app_bid, int release)
{
	struct mb b;
	if (sc.in_present) return;
	sc.in_present = 1;
	int src = s->latest, tgt = src < 0 ? 0 : 1 - src;
	sc_wait_free(s, tgt);
	size_t sz = (size_t)s->stride * s->h;
	uint8_t *dst = s->back[tgt].map;
	if (app_bid) {
		memcpy(dst, wl.spool[wl.sbuf[app_bid].pool].map + wl.sbuf[app_bid].off, sz);
		if (release) {
			mb_start(&b, app_bid, WL_BUFFER_RELEASE);
			mb_send(&b, &cli); /* we have our own copy */
		}
	} else {
		memcpy(dst, s->back[src].map, sz);
		if (s->back[src].cvalid) sc_restore(s, dst, &s->back[src]);
	}
	video_frame(s, dst, sz); /* video hole (video.c) */
	s->back[tgt].cvalid = 0;
	if (s == sc.act && sc.visible && ptr.mouse) sc_draw(s, dst, &s->back[tgt]);
	mb_start(&b, s->surf, WL_SURFACE_ATTACH);
	mb_u(&b, s->back[tgt].id);
	mb_u(&b, 0);
	mb_u(&b, 0);
	mb_send(&b, &srv);
	mb_start(&b, s->surf, WL_SURFACE_DAMAGE);
	mb_u(&b, 0);
	mb_u(&b, 0);
	mb_u(&b, s->w);
	mb_u(&b, s->h);
	mb_send(&b, &srv);
	mb_start(&b, s->surf, WL_SURFACE_COMMIT);
	mb_send(&b, &srv);
	s->back[tgt].busy = 1;
	s->latest = tgt;
	sc.dirty = 0;
	sc.in_present = 0;
}

/* the frame copies are needed: the arrow (pointer mode), the video hole or its 2 s key grace, XDGSHIM_CLEAR.
 * With XDGSHIM_HOLE=clear the video hole needs no copy (the hole is already real and video_frame() passes
 * the pixels through), so the hole is ignored here and the buffers are freed unless the arrow needs them. */
static int sc_needed(const struct scs *s)
{
	if (ptr.mouse || cfg.clear_all) return 1;
	if (cfg.hole_clear) return 0;
	return s->surf == vid.export_surf && (vid.hole_on || now_s() < vid.key_grace_until);
}

/* app buffer `bid` is a live shm buffer in a mapped pool, in a format the shim can copy */
static int buf_ok(uint32_t bid)
{
	return bid && bid < MAXID && wl.sbuf[bid].pool && wl.spool[wl.sbuf[bid].pool].map && wl.sbuf[bid].fmt <= 1 &&
	       wl.sbuf[bid].off + (size_t)wl.sbuf[bid].stride * wl.sbuf[bid].h <= wl.spool[wl.sbuf[bid].pool].size;
}

/* drop the two shim buffers of `s` (ids come back through delete_id) */
static void sc_free(struct scs *s)
{
	struct mb b;
	if (!s->ready) return;
	for (int i = 0; i < 2; i++) {
		mb_start(&b, s->back[i].id, WL_BUFFER_DESTROY);
		mb_send(&b, &srv);
		s->back[i].id = 0;
		s->back[i].busy = 0;
	}
	munmap(s->base, s->total);
	s->base = NULL;
	s->ready = 0;
	s->latest = -1;
	D("soft cursor buffers for wl_surface %u freed\n", s->surf);
}

/* the copies are needed again (pointer mode on, a video started) while frames pass through: copy the app's frame on
 * screen into new buffers now, instead of waiting for the app's next commit */
void sc_wake(struct scs *s)
{
	if (!s || s->mode != 1 || sc.in_present || !sc_needed(s)) return;
	if (s->ready) {
		sc_refresh(s);
		return;
	}
	uint32_t bid = s->shown;
	if (!buf_ok(bid) || !sc_setup(s, wl.sbuf[bid].w, wl.sbuf[bid].h, wl.sbuf[bid].stride, wl.sbuf[bid].fmt))
		return; /* the next commit sets them up */
	s->shown = 0;
	sc_present(s, bid, 0); /* the compositor still holds bid and releases it when our buffer replaces it */
}

/* the app committed toplevel `s` with s->pending attached */
void sc_commit(struct scs *s)
{
	struct mb b;
	uint32_t bid = s->pending;
	s->pending = 0;
	if (!buf_ok(bid) || !sc_needed(s)) goto passthru;
	if (s->ready && (wl.sbuf[bid].w != (uint32_t)s->w || wl.sbuf[bid].h != (uint32_t)s->h ||
	                 wl.sbuf[bid].stride != (uint32_t)s->stride))
		sc_free(s); /* the window size changed: new buffers below */
	if (!s->ready && !sc_setup(s, wl.sbuf[bid].w, wl.sbuf[bid].h, wl.sbuf[bid].stride, wl.sbuf[bid].fmt)) {
		static int ndefer; /* retried on every later commit */
		if (ndefer++ % 100 == 0)
			D("soft cursor setup deferred (spare ids %d, wl_shm %u), retrying on next commit\n", wl.nspare,
			  wl.shm_id);
		goto passthru;
	}
	s->shown = 0;
	sc_present(s, bid, 1);
	return;
passthru: /* show the app's own buffer, no arrow */
	mb_start(&b, s->surf, WL_SURFACE_ATTACH);
	mb_u(&b, bid);
	mb_u(&b, 0);
	mb_u(&b, 0);
	mb_send(&b, &srv);
	mb_start(&b, s->surf, WL_SURFACE_DAMAGE);
	mb_u(&b, 0);
	mb_u(&b, 0);
	mb_u(&b, 0x7fffffff);
	mb_u(&b, 0x7fffffff);
	mb_send(&b, &srv);
	mb_start(&b, s->surf, WL_SURFACE_COMMIT);
	mb_send(&b, &srv);
	s->shown = bid;
	sc_free(s); /* our buffers are no longer on screen */
}

/* re-present `s` (arrow added/moved/removed) if it has a frame and a free buffer */
void sc_refresh(struct scs *s)
{
	if (!s || s->mode != 1 || !s->ready || s->latest < 0) {
		if (s == sc.act) sc.dirty = 0;
		return;
	}
	if (s->back[1 - s->latest].busy) {
		if (s == sc.act) sc.dirty = 1;
		return;
	} /* retried from dpad_tick / on release */
	sc_present(s, 0, 0);
}

void sc_cursor_refresh(void)
{
	sc_refresh(sc.act);
}

/* pointer focus moves to toplevel `s` (new window opened, or the one above it closed) */
void sc_activate(struct scs *s)
{
	struct mb m;
	struct scs *old = sc.act;
	if (old == s) return;
	if (ptr.obj && ptr.in && wl.main_surf) {
		mb_start(&m, ptr.obj, WL_POINTER_LEAVE);
		mb_u(&m, wl.synth_serial++);
		mb_u(&m, wl.main_surf);
		mb_send(&m, &cli);
	}
	ptr.in = 0; /* re-entered lazily on the next D-pad input */
	sc.act = s;
	wl.main_surf = s ? s->surf : 0;
	D("active toplevel -> wl_surface %u\n", wl.main_surf);
	if (old && old->used) sc_refresh(old); /* erase the arrow there */
	if (s) sc_refresh(s);
}

struct scs *sc_add(uint32_t surf)
{
	struct scs *s = sc_find(surf);
	if (s) return s;
	for (int i = 0; i < MAXSC; i++)
		if (!sc.top[i].used) {
			memset(&sc.top[i], 0, sizeof sc.top[i]);
			sc.top[i].used = 1;
			sc.top[i].seq = ++sc.seq;
			sc.top[i].surf = surf;
			sc.top[i].latest = -1;
			return &sc.top[i];
		}
	return NULL;
}

/* toplevel destroyed: free its buffers (ids come back through delete_id) */
void sc_remove(uint32_t surf)
{
	struct scs *s = sc_find(surf);
	if (!s) return;
	sc_free(s);
	int was_active = s == sc.act;
	s->used = 0;
	if (was_active) {
		sc.act = NULL;
		sc_activate(sc_topmost());
	}
}
