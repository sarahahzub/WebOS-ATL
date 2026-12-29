/* proxy.c: the message pump. Every message is read whole, decoded only as far as on_request() (client ->
 * compositor) or on_event() (compositor -> client) need, and forwarded unchanged unless they return 0. */

#include "xdgshim.h"

struct side cli, srv;
struct home_state home;
/* the app's first toplevel (its card) and the dialogs open over it (GTK's file and folder pickers for Android's
 * OPEN_DOCUMENT and OPEN_DOCUMENT_TREE). webOS minimizes the card when a dialog goes full screen over it, and that
 * was taken for Home: the app was closed 3 s after a picker opened (mpvEx). While a dialog is open the card's
 * minimize is not Home; when the last dialog goes, the card is put back full screen. */
static uint32_t card_top;
static int n_dialogs, card_under_dialog;
struct proxy_state wl; /* zero-filled (.bss: its id tables are 3.4 MB); main() sets the non-zero start values */

static void make_toplevel(uint32_t top, uint32_t xs);
static int on_request(const uint32_t *m, uint32_t size, const int *fds, int nfds);
static int on_event(const uint32_t *m, uint32_t size, const int *fds, int nfds);

static void make_toplevel(uint32_t top, uint32_t xs)
{
	struct mb m;
	uint32_t surf = wl.surf_of[xs];
	wl.surf_of[top] = surf;
	wl.xsurf_of[top] = xs;
	if (!card_top)
		card_top = top;
	else
		n_dialogs++;
	{
		struct scs *ns = sc_add(surf);
		if (cfg.soft_cursor && ns)
			sc_activate(ns);
		else if (!wl.main_surf)
			wl.main_surf = surf;
	}
	mb_start(&m, xs, WL_SHELL_SURFACE_SET_TOPLEVEL);
	mb_send(&m, &srv);
	if (wl.webos_id) {
		mb_start(&m, wl.webos_id, WL_WEBOS_SHELL_GET_SHELL_SURFACE);
		mb_u(&m, top);
		mb_u(&m, surf);
		mb_send(&m, &srv);
		mb_start(&m, top, WL_WEBOS_SHELL_SURFACE_SET_PROPERTY);
		mb_s(&m, "appId");
		mb_s(&m, cfg.appid);
		mb_send(&m, &srv);
		try_export();
		try_group();
		{ /* first toplevel = the app card; later ones (dialogs, sheets) use XDGSHIM_DIALOG_TYPE if set */
			static int ntop;
			const char *wt = "_WEBOS_WINDOW_TYPE_CARD";
			if (ntop++ > 0 && getenv("XDGSHIM_DIALOG_TYPE")) wt = getenv("XDGSHIM_DIALOG_TYPE");
			mb_start(&m, top, WL_WEBOS_SHELL_SURFACE_SET_PROPERTY);
			mb_s(&m, "_WEBOS_WINDOW_TYPE");
			mb_s(&m, wt);
			mb_send(&m, &srv);
			D("toplevel window type %s\n", wt);
		}
		/* BACK goes to the app (ATL maps it to onBackPressed) instead of webOS's "exit app?" prompt */
		mb_start(&m, top, WL_WEBOS_SHELL_SURFACE_SET_PROPERTY);
		mb_s(&m, "_WEBOS_ACCESS_POLICY_KEYS_BACK");
		mb_s(&m, "true");
		mb_send(&m, &srv);
		mb_start(&m, top, WL_WEBOS_SHELL_SURFACE_SET_PROPERTY);
		mb_s(&m, "_WEBOS_ACCESS_POLICY_KEYS_GUIDE");
		mb_s(&m, "true");
		mb_send(&m, &srv);
		/* ...and BACK in the window's key mask. The default mask (0xfffffff8) has no HOME/BACK/EXIT; outside a
		 * surface group the policy alone brought BACK, but in one (XDGSHIM_GROUP, every app since the web
		 * engine layer) the compositor routes keys by mask: BACK reached no window (TV 2026-12-03: arrows and
		 * OK did, BACK not, in every app). HOME and EXIT stay with webOS. */
		mb_start(&m, top, WL_WEBOS_SHELL_SURFACE_SET_KEY_MASK);
		mb_u(&m, WEBOS_KEY_MASK_DEFAULT | WEBOS_KEY_MASK_BACK);
		mb_send(&m, &srv);
	} else {
		fprintf(stderr, "xdgshim: toplevel %u before wl_webos_shell was bound; no webos surface\n", top);
		dummy_region(top);
	}
	/* xdg_toplevel.configure(w, h, states) then xdg_surface.configure */
	const uint32_t st[2] = {XDG_TOPLEVEL_STATE_FULLSCREEN, XDG_TOPLEVEL_STATE_ACTIVATED};
	mb_start(&m, top, XDG_TOPLEVEL_CONFIGURE);
	mb_u(&m, cfg.w);
	mb_u(&m, cfg.h);
	mb_a(&m, st, 2);
	mb_send(&m, &cli);
	mb_start(&m, xs, XDG_SURFACE_CONFIGURE);
	mb_u(&m, wl.serial++);
	mb_send(&m, &cli);
	D("toplevel %u (xdg_surface %u, wl_surface %u) appId=%s\n", top, xs, surf, cfg.appid);
}

/* Gap-fill: a swallowed client message carrying a new object id leaves the compositor's object map
   one slot behind the client's counter, so the client's next new id is rejected by libwayland-server
   (wl_map_reserve_new: new ids must be dense, i <= count). Fill the swallowed id at once with a dummy wl_region
   on the client's wl_compositor — regions take no events and are never destroyed, so the slot stays occupied and
   later dense ids stay legal. One fill per swallowed 'n' message: the fake bind and each stub get_data_device /
   create_data_source. The id keeps its stub type client-side (the region takes no events, so the two views of
   the id never collide). */
static void gap_fill(uint32_t id)
{
	dummy_region(id);
	D("gap-fill: wl_region for swallowed id %u\n", id);
}

/* webOS 3's compositor (Qt 5.1) ignores a commit without a new buffer, and a new buffer without damage does not count
   as a change: neither is answered with wl_callback.done. GTK sends both when a window property or nothing visible
   changed, and draws and lays out nothing more until the answer is there. by_shim: the shim draws the cursor into this
   frame and marks all of it itself (cursor.c). */
enum { NEW_BUFFER = 1, NEW_DAMAGE = 2 };
static struct {
	uint32_t surf, cb;
} waiting[16];
static int n_waiting;

static void track_commit(uint32_t surf, uint32_t op, const uint32_t *a, uint32_t size, int by_shim)
{
	struct mb m;
	int state = wl.surf_new[surf], keep = 0;

	if (op == WL_SURFACE_ATTACH && size == 20) wl.surf_new[surf] = a[0] ? state | NEW_BUFFER : state & ~NEW_BUFFER;
	if ((op == WL_SURFACE_DAMAGE || op == WL_SURFACE_DAMAGE_BUFFER) && size == 24 && (int32_t)a[2] > 0 &&
	    (int32_t)a[3] > 0)
		wl.surf_new[surf] = state | NEW_DAMAGE;
	if (op == WL_SURFACE_FRAME && n_waiting < 16) {
		waiting[n_waiting].surf = surf;
		waiting[n_waiting++].cb = a[0];
	}
	if (op != WL_SURFACE_COMMIT && op != WL_SURFACE_DESTROY) return;
	for (int i = 0; i < n_waiting; i++) {
		if (waiting[i].surf != surf) {
			waiting[keep++] = waiting[i];
			continue;
		}
		if (op == WL_SURFACE_DESTROY || by_shim || !wl.allowed_surf[surf] || wl.hidden_surf[surf]) continue;
		if (state == NEW_BUFFER) {
			mb_start(&m, surf, WL_SURFACE_DAMAGE);
			mb_u(&m, 0);
			mb_u(&m, 0);
			mb_u(&m, 0x7fffffff);
			mb_u(&m, 0x7fffffff);
			mb_send(&m, &srv);
			state |= NEW_DAMAGE;
		} else if (!(state & NEW_BUFFER)) {
			mb_start(&m, waiting[i].cb, WL_CALLBACK_DONE);
			mb_u(&m, (uint32_t)(uint64_t)(now_s() * 1000));
			mb_send(&m, &cli);
			D("%.2f commit without a new buffer on wl_surface %u: answered here\n", now_s(), surf);
		}
	}
	n_waiting = keep;
	wl.surf_new[surf] = 0;
}

/* client -> server. return 1 if forwarded verbatim. */
static int on_request(const uint32_t *m, uint32_t size, const int *fds, int nfds)
{
	uint32_t obj = m[0], op = m[1] & 0xffff;
	const uint32_t *a = m + 2;
	struct mb b;
	int t = gettype(obj);
	(void)fds; /* this handler never forwards the message itself; create_pool takes its fd from cfdq */
	(void)nfds;

	if (obj == WL_DISPLAY_ID && op == WL_DISPLAY_SYNC) {
		settype(a[0], T_CB);
		return 1;
	}
	if (obj == WL_DISPLAY_ID && op == WL_DISPLAY_GET_REGISTRY) {
		settype(a[0], T_REG);
		wl.reg_id = a[0];
		return 1;
	}
	/* zwp_linux_dmabuf_v1 (ARM's Mali EGL sends its buffers this way, Mesa uses wl_drm): the objects it creates
	   must be typed, or the dma-buf fd of params.add and the feedback's format table never got their fd, and LG's
	   compositor ended the client ("invalid arguments for zwp_linux_buffer_params_v1.add"; GTK: "Error flushing
	   display: Invalid argument" on Mali TVs: a 2025 QNED, an LG C1, webOS 11.2) */
	if (t == T_MALI) {
		if (op == 0) settype(a[0], T_BUF); /* create_buffer(new_id wl_buffer, ...) */
		return 1;
	}
	if (t == T_DMABUF) {
		if (op == 1) settype(a[0], T_DMAPAR); /* create_params(params_id) */
		if (op == 2 || op == 3)
			settype(a[0], T_DMAFB); /* get_default_feedback(id), get_surface_feedback(id, s) */
		return 1;
	}
	if (t == T_REG && op == WL_REGISTRY_BIND) {
		uint32_t name = a[0], w;
		const char *iface = str_arg(a + 1, &w);
		uint32_t ver = a[1 + w], id = a[2 + w];
		if (name == FAKE_NAME) {
			settype(id, T_XWM);
			mb_start(&b, obj, WL_REGISTRY_BIND);
			mb_u(&b, wl.shell_name);
			mb_s(&b, "wl_shell");
			mb_u(&b, 1);
			mb_u(&b, id);
			mb_send(&b, &srv);
			D("xdg_wm_base bound as wl_shell id %u\n", id);
			return 0;
		}
		if (name == FAKE_TI) { /* -> text_model_factory at the same id */
			settype(id, T_TIM);
			mb_start(&b, obj, WL_REGISTRY_BIND);
			mb_u(&b, ime.tmf_name);
			mb_s(&b, "text_model_factory");
			mb_u(&b, 1);
			mb_u(&b, id);
			mb_send(&b, &srv);
			D("text: zwp_text_input_manager_v3 bound as text_model_factory %u\n", id);
			return 0;
		}
		if (name == FAKE_DDM) { /* -> the stub data-device-manager: no server object behind it */
			settype(id, T_DDM);
			gap_fill(id);
			D("wl_data_device_manager (stub) bound id %u\n", id);
			return 0;
		}
		if (!strcmp(iface, "wl_compositor")) {
			wl.comp_id = id;
			settype(id, T_COMP);
		}
		if (!strcmp(iface, "wl_seat")) settype(id, T_SEAT);
		if (!strcmp(iface, "wl_drm")) settype(id, T_DRM);
		if (!strcmp(iface, "zwp_linux_dmabuf_v1")) settype(id, T_DMABUF);
		if (!strcmp(iface, "mali_buffer_sharing")) settype(id, T_MALI);
		if (!strcmp(iface, "wl_shm")) {
			settype(id, T_SHM);
			wl.shm_id = id;
		}
		if (!strcmp(iface, "wl_subcompositor")) {
			settype(id, T_SUBC);
			wl.subc_id = id;
		}
		(void)ver;
		return 1;
	}
	/* XDGSHIM_NOOPAQUE=1: drop wl_surface.set_opaque_region so the compositor blends the window's alpha
	   (video plane below a transparent hole punched by ATL) */
	if (cfg.no_opaque && t == T_SURF && op == WL_SURFACE_SET_OPAQUE_REGION) {
		D("dropped set_opaque_region on wl_surface %u\n", obj);
		return 0;
	}
	/* XDGSHIM_ALPHA=1: log format and centre/corner pixels of attached shm frames (every 2 s) */
	if (cfg.alpha_debug && t == T_SURF && op == WL_SURFACE_ATTACH && a[0] && a[0] < MAXID && wl.sbuf[a[0]].pool &&
	    wl.spool[wl.sbuf[a[0]].pool].map) {
		static time_t last;
		time_t now = time(NULL);
		uint32_t bid = a[0];
		if (now - last >= 2 && wl.sbuf[bid].off + (size_t)wl.sbuf[bid].stride * wl.sbuf[bid].h <=
		                           wl.spool[wl.sbuf[bid].pool].size) {
			last = now;
			const uint8_t *pix = wl.spool[wl.sbuf[bid].pool].map + wl.sbuf[bid].off;
			uint32_t w = wl.sbuf[bid].w, h = wl.sbuf[bid].h, st = wl.sbuf[bid].stride, c, k;
			memcpy(&c, pix + (size_t)st * (h / 2) + (w / 2) * 4, 4);
			const char *xy = getenv("XDGSHIM_ALPHA_XY"); /* "x,y" probe point, default top-left */
			uint32_t px_x = 10, px_y = 0;
			if (xy) sscanf(xy, "%u,%u", &px_x, &px_y);
			if (px_x >= w) px_x = w - 1;
			if (px_y >= h) px_y = h - 1;
			memcpy(&k, pix + (size_t)st * px_y + px_x * 4, 4);
			fprintf(stderr, "xdgshim: surf %u buf %u fmt %u %ux%u centre %08x probe %08x\n", obj, bid,
			        wl.sbuf[bid].fmt, w, h, c, k);
		}
	}
	/* toplevel surfaces: composite the soft cursor into shm frames (cursor.c) */
	struct scs *ss = (cfg.soft_cursor && t == T_SURF) ? sc_find(obj) : NULL;
	if (t == T_SURF && obj < MAXID) track_commit(obj, op, a, size, ss && ss->mode == 1 && ss->pending);
	if (ss) {
		if (op == WL_SURFACE_ATTACH) { /* (buffer, x, y) */
			uint32_t bid = a[0];
			if (!bid) {
				ss->pending = 0;
				return 1;
			}
			if (bid < MAXID && wl.sbuf[bid].pool && wl.spool[wl.sbuf[bid].pool].map) {
				ss->mode = 1;
				ss->pending = bid;
				return 0;
			}
			if (ss->mode != 2)
				D("wl_surface %u: buffer %u is not shm (pool %u), no soft cursor\n", obj, bid,
				  bid < MAXID ? wl.sbuf[bid].pool : 0);
			ss->mode = 2;
			ss->pending = 0;
			return 1; /* EGL / unknown buffer: untouched */
		}
		if (ss->mode == 1 && (op == WL_SURFACE_DAMAGE || op == WL_SURFACE_DAMAGE_BUFFER))
			return 0; /* we damage the whole frame */
		if (ss->mode == 1 && op == WL_SURFACE_COMMIT && ss->pending) {
			sc_commit(ss);
			return 0;
		}
		if (op == WL_SURFACE_DESTROY) sc_remove(obj); /* forwarded below */
	}
	/* wl_surface.attach(buffer, x, y) on a popup surface: attach NULL instead. LSM would show any
	   mapped wl_shell_surface as its own appId-less card, hiding the app (and SAM then raises Home). */
	if (t == T_SURF && op == WL_SURFACE_ATTACH && size == 20 && (wl.hidden_surf[obj] || !wl.allowed_surf[obj])) {
		wl.last_buf[obj] = a[0];
		mb_start(&b, obj, WL_SURFACE_ATTACH);
		mb_u(&b, 0);
		mb_u(&b, 0);
		mb_u(&b, 0);
		mb_send(&b, &srv);
		return 0;
	}
	if (cfg.debug && t == T_SURF && op == WL_SURFACE_ATTACH && size == 20 && a[0] && obj != wl.main_surf &&
	    obj < MAXID && !wl.dbg_att[obj]) {
		wl.dbg_att[obj] = 1;
		D("%.2f first buffer on wl_surface %u (not the main one)\n", now_s(), obj);
	}
	if (t == T_SURF && op == WL_SURFACE_FRAME) settype(a[0], T_CB); /* its id is harvestable too */
	if (t == T_TIM || t == T_TI) {
		ti_request(t, obj, op, a);
		return 0;
	}
	switch (t) {
	case T_COMP:
		if (op == WL_COMPOSITOR_CREATE_SURFACE) {
			settype(a[0], T_SURF);
			wl.allowed_surf[a[0]] = 0;
			wl.hidden_surf[a[0]] = 0;
			wl.dbg_att[a[0]] = 0;
			wl.surf_new[a[0]] = 0;
			D("%.2f create_surface %u\n", now_s(), a[0]);
		}
		return 1;
	case T_SUBC:
		if (op == WL_SUBCOMPOSITOR_GET_SUBSURFACE && a[1] < MAXID)
			wl.allowed_surf[a[1]] = 1; /* (id, surface, parent) */
		if (op == WL_SUBCOMPOSITOR_GET_SUBSURFACE && cfg.no_subsurf && a[1] < MAXID) {
			wl.hidden_surf[a[1]] = 1;
			wl.allowed_surf[a[1]] = 0;
		} /* XDGSHIM_SUBSURF=0 */
		if (op == WL_SUBCOMPOSITOR_GET_SUBSURFACE)
			D("%.2f subsurface %u: wl_surface %u on %u\n", now_s(), a[0], a[1], a[2]);
		return 1;
	case T_SEAT:
		if (op == WL_SEAT_GET_POINTER) {
			settype(a[0], T_PTR);
			if (!ptr.obj) ptr.obj = a[0];
		}
		if (op == WL_SEAT_GET_KEYBOARD) settype(a[0], T_KBD);
		return 1;
	case T_PTR:
		/* set_cursor: the shim draws the arrow itself; a client cursor surface mapped by LSM would
		   become an appId-less card that minimizes the app. Drop it and keep that surface unmapped. */
		if (op == WL_POINTER_SET_CURSOR) {
			if (a[1] && a[1] < MAXID) wl.hidden_surf[a[1]] = 1;
			return 0;
		}
		return 1;
	case T_SHM:
		if (op == WL_SHM_CREATE_POOL && wl.ncfdq > wl.fd_used) { /* (id, fd, size) */
			int fd = wl.cfdq[wl.fd_used++];
			uint32_t pid = a[0], sz = a[1];
			settype(pid, T_POOL);
			if (pid < MAXID) {
				if (wl.spool[pid].map) munmap(wl.spool[pid].map, wl.spool[pid].size);
				if (wl.spool[pid].fd > 0) close(wl.spool[pid].fd);
				void *mp = mmap(NULL, sz, PROT_READ, MAP_SHARED, fd, 0);
				wl.spool[pid].map = mp == MAP_FAILED ? NULL : mp;
				wl.spool[pid].size = sz;
				wl.spool[pid].fd = dup(fd);
			}
		}
		return 1;
	case T_POOL:
		if (op == WL_SHM_POOL_CREATE_BUFFER && a[0] < MAXID) { /* (id, offset, w, h, stride, format) */
			settype(a[0], T_BUF);
			wl.sbuf[a[0]].pool = obj;
			wl.sbuf[a[0]].off = a[1];
			wl.sbuf[a[0]].w = a[2];
			wl.sbuf[a[0]].h = a[3];
			wl.sbuf[a[0]].stride = a[4];
			wl.sbuf[a[0]].fmt = a[5];
		} else if (op == WL_SHM_POOL_RESIZE && obj < MAXID && wl.spool[obj].fd > 0) { /* (size) */
			if (wl.spool[obj].map) munmap(wl.spool[obj].map, wl.spool[obj].size);
			void *mp = mmap(NULL, a[0], PROT_READ, MAP_SHARED, wl.spool[obj].fd, 0);
			wl.spool[obj].map = mp == MAP_FAILED ? NULL : mp;
			wl.spool[obj].size = a[0];
		}
		return 1;
	case T_BUF:
		if (op == WL_BUFFER_DESTROY && obj < MAXID) memset(&wl.sbuf[obj], 0, sizeof wl.sbuf[obj]);
		return 1;
	case T_DDM: /* stub manager: GTK only needs the objects to exist so it binds the seat */
		if (op == WL_DATA_DEVICE_MANAGER_CREATE_DATA_SOURCE) {
			settype(a[0], T_DSRC);
			gap_fill(a[0]);
		}
		if (op == WL_DATA_DEVICE_MANAGER_GET_DATA_DEVICE) {
			settype(a[0], T_DDEV);
			gap_fill(a[0]);
		}
		return 0;
	case T_DSRC: /* stub source: offers and actions accepted, no data ever moves */
		if (op == WL_DATA_SOURCE_DESTROY && obj < MAXID) settype(obj, T_NONE);
		return 0;
	case T_DDEV: /* stub device: selections and drags accepted, never delivered */
		if (op == WL_DATA_DEVICE_RELEASE && obj < MAXID) settype(obj, T_NONE);
		return 0;
	case T_XWM:
		if (op == XDG_WM_BASE_CREATE_POSITIONER) {
			settype(a[0], T_XPOS);
			dummy_region(a[0]);
		} else if (op == XDG_WM_BASE_GET_XDG_SURFACE) {
			settype(a[0], T_XSURF);
			wl.surf_of[a[0]] = a[1];
			D("%.2f xdg_surface %u on wl_surface %u\n", now_s(), a[0], a[1]);
			if (a[1] < MAXID) wl.allowed_surf[a[1]] = 1;
			mb_start(&b, obj, WL_SHELL_GET_SHELL_SURFACE);
			mb_u(&b, a[0]);
			mb_u(&b, a[1]);
			mb_send(&b, &srv);
		}
		return 0; /* destroy, pong: drop */
	case T_XSURF:
		if (op == XDG_SURFACE_GET_TOPLEVEL) {
			settype(a[0], T_XTOP);
			make_toplevel(a[0], obj);
		} else if (op == XDG_SURFACE_GET_POPUP) { /* keep its surface unmapped */
			settype(a[0], T_XPOP);
			dummy_region(a[0]);
			if (wl.surf_of[obj] < MAXID) {
				wl.hidden_surf[wl.surf_of[obj]] = 1;
				wl.allowed_surf[wl.surf_of[obj]] = 0;
			}
			D("popup %u on wl_surface %u hidden\n", a[0], wl.surf_of[obj]);
		}
		return 0;
	case T_XTOP:
		if (op != XDG_TOPLEVEL_SET_TITLE) D("%.2f xdg_toplevel %u request %u (dropped)\n", now_s(), obj, op);
		if (op == XDG_TOPLEVEL_DESTROY && obj == card_top) {
			card_top = 0;
		} else if (op == XDG_TOPLEVEL_DESTROY && n_dialogs > 0 && --n_dialogs == 0 && card_under_dialog &&
		           card_top) {
			card_under_dialog = 0;
			D("%.2f last dialog closed: card %u full screen again\n", now_s(), card_top);
			mb_start(&b, card_top, WL_WEBOS_SHELL_SURFACE_SET_STATE);
			mb_u(&b, WL_WEBOS_SHELL_SURFACE_STATE_FULLSCREEN);
			mb_send(&b, &srv);
		}
		if (op == XDG_TOPLEVEL_SET_TITLE && size > 12) {
			uint32_t w;
			mb_start(&b, wl.xsurf_of[obj], WL_SHELL_SURFACE_SET_TITLE);
			mb_s(&b, str_arg(a, &w));
			mb_send(&b, &srv);
		}
		return 0;
	case T_XPOS:
	case T_XPOP:
		if (op == XDG_POSITIONER_DESTROY) {
			mb_start(&b, obj, WL_REGION_DESTROY);
			mb_send(&b, &srv);
		} /* both are dummy wl_regions */
		return 0;
	}
	return 1;
}

/* server -> client. return 1 if forwarded verbatim. */
static int on_event(const uint32_t *m, uint32_t size, const int *fds, int nfds)
{
	uint32_t obj = m[0], op = m[1] & 0xffff;
	const uint32_t *a = m + 2;
	struct mb b;
	int t = gettype(obj);
	(void)size;
	/* fds are the message's own (pump() worked them out from its signature) and are passed through when
	   this handler forwards the message itself below; registry globals never carry one. */

	if (obj == WL_DISPLAY_ID && op == WL_DISPLAY_ERROR) {
		uint32_t w;
		fprintf(stderr, "xdgshim: COMPOSITOR ERROR obj %u code %u: %s\n", a[0], a[1], str_arg(a + 2, &w));
		return 1;
	}
	if (obj == WL_DISPLAY_ID && op == WL_DISPLAY_DELETE_ID) {
		uint32_t id = a[0];
		if (gettype(id) == T_TI)
			return 0; /* text_model behind a live client text_input: keep the client's id */
		if (gettype(id) == T_TM) {
			if (id == ime.tm_id) ime.tm_id = 0, ime.tm_active = ime.tm_shown = 0;
			settype(id, T_BACK);
		}
		if (gettype(id) == T_BACK) { /* id of one of our own objects: back to the spare pool */
			settype(id, T_NONE);
			if (wl.nspare < 16) wl.spare[wl.nspare++] = id;
			return 0;
		}
		if (gettype(id) == T_CB && wl.webos_id && wl.nspare < 16) { /* keep a few spare ids for the shim */
			wl.spare[wl.nspare++] = id;
			settype(id, T_NONE);
			try_export();
			try_group();
			return 0;
		}
		if (gettype(id) == T_CB && !wl.webos_id && wl.webos_name && wl.reg_id) {
			wl.webos_id = id;
			settype(id, T_NONE);
			mb_start(&b, wl.reg_id, WL_REGISTRY_BIND);
			mb_u(&b, wl.webos_name);
			mb_s(&b, "wl_webos_shell");
			mb_u(&b, wl.webos_ver);
			mb_u(&b, id);
			mb_send(&b, &srv);
			D("wl_webos_shell bound at harvested id %u\n", id);
			return 0;
		}
		if (id < MAXID) {
			wl.type[id] = T_NONE;
			wl.hidden_surf[id] = 0;
		}
		return 1;
	}
	if (t == T_REG && op == WL_REGISTRY_GLOBAL) {
		uint32_t w;
		const char *iface = str_arg(a + 1, &w);
		if (!strcmp(iface, "wl_webos_shell")) {
			wl.webos_name = a[0];
			wl.webos_ver = a[1 + w] > 1 ? 1 : a[1 + w];
		}
		if (!strcmp(iface, "wl_webos_surface_group_compositor")) grp.comp_name = a[0];
		if (!strcmp(iface, "wl_webos_foreign"))
			vid.foreign_name = a[0], vid.foreign_ver = a[1 + w] ? a[1 + w] : 1;
		if (!strcmp(iface, "wl_data_device_manager")) {
			wl.ddm_seen = 1;
			wl.ddm_ver = a[1 + w];
		}
		if (!strcmp(iface, "wl_subcompositor")) wl.subc_seen = 1;
		if (!strcmp(iface, "text_model_factory") && cfg.text_input) {
			ime.tmf_name = a[0];
			out(&cli, fds, nfds, m, size);
			mb_start(&b, obj, WL_REGISTRY_GLOBAL);
			mb_u(&b, FAKE_TI);
			mb_s(&b, "zwp_text_input_manager_v3");
			mb_u(&b, 1);
			mb_send(&b, &cli);
			return 0;
		}
		if (!strcmp(iface, "wl_shell")) {
			wl.shell_name = a[0];
			out(&cli, fds, nfds, m, size);
			mb_start(&b, obj, WL_REGISTRY_GLOBAL);
			mb_u(&b, FAKE_NAME);
			mb_s(&b, "xdg_wm_base");
			mb_u(&b, 1);
			mb_send(&b, &cli);
			return 0;
		}
		return 1;
	}
	if (t == T_EXPORTED) { /* window_id_assigned(window_id, type) */
		uint32_t w;
		const char *wid = str_arg(a, &w);
		fprintf(stderr, "xdgshim: exported window id %s (type %u)\n", wid, a[w]);
		if (op == WL_WEBOS_EXPORTED_WINDOW_ID_ASSIGNED && cfg.export_path) {
			char tmp[160];
			snprintf(tmp, sizeof tmp, "%s.tmp", cfg.export_path);
			FILE *f = fopen(tmp, "w");
			if (f) {
				fputs(wid, f);
				fclose(f);
				chmod(tmp, 0666);
				rename(tmp, cfg.export_path);
			}
		}
		return 0;
	}
	if (t == T_IMPORTED) {
		uint32_t w;
		if (op == WL_WEBOS_IMPORTED_DESTINATION_REGION_CHANGED)
			fprintf(stderr, "xdgshim: imported: destination_region_changed %u %u\n", a[0], a[1]);
		else if (op == WL_WEBOS_IMPORTED_PUNCHTHROUGH_ATTACHED || op == WL_WEBOS_IMPORTED_PUNCHTHROUGH_DETACHED)
			fprintf(stderr, "xdgshim: imported: punchthrough_%s %s\n",
			        op == WL_WEBOS_IMPORTED_PUNCHTHROUGH_ATTACHED ? "attached" : "detached",
			        str_arg(a, &w));
		else
			fprintf(stderr, "xdgshim: imported: event %u\n", op);
		return 0;
	}
	if (t == T_GROUP) {
		group_event(obj, op);
		return 0;
	}
	if (t == T_FOREIGN || t == T_TIM) return 0;
	if (t == T_TI || t == T_TM) {
		if (obj == ime.tm_id) tm_event(op, a);
		return 0;
	}
	if (t == T_CB && op == WL_CALLBACK_DONE && !wl.globals_logged && wl.reg_id) {
		wl.globals_logged = 1;
		D("compositor globals: wl_webos_shell %s, wl_webos_foreign %s, text_model_factory %s, wl_subcompositor "
		  "%s, wl_data_device_manager %s\n",
		  wl.webos_name ? "yes" : "no", vid.foreign_name ? "yes" : "no", ime.tmf_name ? "yes" : "no",
		  wl.subc_seen ? "yes" : "no", wl.ddm_seen ? "yes" : "no");
		if (!wl.ddm_seen && !cfg.no_ddm) {
			/* webOS 4 offers no wl_data_device_manager, but GTK 4 binds wl_seat only once it has seen one:
			   without it the app gets no input at all. Advertise a v3 stub (sources and devices accepted,
			   no data ever moves: clipboard / drag-and-drop stay off, keys and pointer work). The first
			   sync's done is the roundtrip boundary: every real global has arrived by then, and GTK reads
			   the registry before it runs the seat closure, so the fake is in time. */
			wl.ddm_faked = 1;
			mb_start(&b, wl.reg_id, WL_REGISTRY_GLOBAL);
			mb_u(&b, FAKE_DDM);
			mb_s(&b, "wl_data_device_manager");
			mb_u(&b, 3);
			mb_send(&b, &cli);
			fprintf(stderr, "xdgshim: no wl_data_device_manager from the compositor; faking a v3 stub (GTK "
			                "4 binds wl_seat only once it has seen one)\n");
		}
	}
	switch (t) {
	case T_DDM:
	case T_DDEV:
	case T_DSRC:
		return 0; /* the stub manager's objects: the server never sends events for them */
	case T_BACK:      /* one of our own buffers */
		if (op == WL_BUFFER_RELEASE) {
			for (int k = 0; k < MAXSC; k++)
				for (int i = 0; i < 2; i++)
					if (sc.top[k].used && sc.top[k].back[i].id == obj) sc.top[k].back[i].busy = 0;
			if (sc.dirty && !sc.in_present) sc_cursor_refresh();
		}
		return 0;
	case T_PTR: {
		if (op == WL_POINTER_BUTTON && a[3]) {
			ptr.last_click = now_s();
			ptr.click_x = (int)(ptr.x >> 8);
			ptr.click_y = (int)(ptr.y >> 8);
			ti_click();
		} /* button pressed (text input) */
		int recent =
		    ptr.mouse && (ptr.ok_down || now_s() - ptr.last_dpad < 0.12); /* D-pad in use: our position wins */
		if (op == WL_POINTER_ENTER) {                                     /* (serial, surface, x, y) */
			ptr.obj = obj;
			if (recent) {
				if (ptr.in) return 0;
				ptr.in = 1;
				uint32_t e[6];
				memcpy(e, m, 24);
				e[3] = wl.main_surf;
				e[4] = ptr.x;
				e[5] = ptr.y;
				out(&cli, NULL, 0, e, 24); /* the rewritten enter carries no fd */
				return 0;
			}
			ptr.in = 1;
			ptr.x = a[2];
			ptr.y = a[3];
			if (sc.visible) {
				sc.visible = 0;
				sc_cursor_refresh();
			} /* a real pointer: hide our arrow */
		} else if (op == WL_POINTER_LEAVE) {
			if (recent) return 0;
			if (obj == ptr.obj) ptr.in = 0;
		} else if (op == WL_POINTER_MOTION && obj == ptr.obj) { /* (time, x, y) */
			if (recent) return 0;
			if (sc.visible) {
				sc.visible = 0;
				sc_cursor_refresh();
			}
			ptr.x = a[1];
			ptr.y = a[2];
		}
		return 1;
	}
	case T_KBD:
		if (op == WL_KEYBOARD_ENTER) { /* (serial, surface, keys) */
			if (ime.kbd_swallowed && ime.kbd_focus == obj) {
				ime.kbd_swallowed = 0;
				D("text: keyboard enter swallowed (client still focused)\n");
				return 0;
			}
			ime.kbd_focus = obj;
			ime.kbd_surf = a[1];
			ti_enter();
			D("%.2f keyboard %u enter wl_surface %u\n", now_s(), obj, a[1]);
			group_shown(a[1]);
		}
		if (op == WL_KEYBOARD_LEAVE && ime.tm_active &&
		    obj == ime.kbd_focus) { /* leave while the LG keyboard is up: keep GTK focused */
			ime.kbd_swallowed = 1;
			D("text: keyboard leave swallowed (VKB up)\n");
			return 0;
		}
		if (op == WL_KEYBOARD_LEAVE && obj == ime.kbd_focus) {
			dpad_reset();
			ime.kbd_swallowed = 0;
		}
		/* wl_keyboard.repeat_info: preserve disabled repeat and slower seats. */
		if (op == 5 && size == 16 && a[0] && (a[0] > 20 || a[1] < 400)) {
			uint32_t e[4] = {m[0], m[1], a[0] > 20 ? 20 : a[0], a[1] < 400 ? 400 : a[1]};
			out(&cli, NULL, 0, e, sizeof e);
			return 0;
		}
		if (op == WL_KEYBOARD_KEY && size < 24) return 0;
		if (op == WL_KEYBOARD_KEY && remote_code(a[2]) != a[2]) {
			uint32_t e[6] = {m[0], m[1], a[0], a[1], remote_code(a[2]), a[3]};
			out(&cli, NULL, 0, e, sizeof e);
			return 0;
		}
		if (op == WL_KEYBOARD_KEY && dpad_key(a[2], a[3])) return 0; /* (serial, time, key, state) */
		if (op == WL_KEYBOARD_KEY && a[3] && (a[2] == KEY_ENTER || a[2] == KEY_OK || a[2] == KEY_KPENTER))
			ti_ok(); /* focus mode: OK goes to the app as a key; it may be on a text field */
		/* LG-private codes above KEY_MAX (1198/1199 come with every Magic Remote pointer move): GTK maps them
		   to keysyms whose "unicode" is not valid UTF-8 and types that into a focused text field (ART aborts in
		   NewStringUTF) */
		if (op == WL_KEYBOARD_KEY && a[2] > KEY_MAX) return 0;
		if (op == WL_KEYBOARD_KEY && (a[2] == KEY_PREVIOUS || a[2] == KEY_BACK) &&
		    now_s() - ime.tm_closed_at < 0.8) {
			D("text: BACK closed the keyboard, not passed on\n");
			return 0;
		}
		return 1;
	case T_XSURF: /* real object: wl_shell_surface */
		if (op == WL_SHELL_SURFACE_PING) {
			mb_start(&b, obj, WL_SHELL_SURFACE_PONG);
			mb_u(&b, a[0]);
			mb_send(&b, &srv);
		}
		return 0;
	case T_XTOP: /* real object: wl_webos_shell_surface */
		D("%.2f webos surface %u event %u (%u)\n", now_s(), obj, op, op < 2 ? a[0] : 0);
		if (op == WL_WEBOS_SHELL_SURFACE_STATE_CHANGED) {
			if (a[0] == WL_WEBOS_SHELL_SURFACE_STATE_MINIMIZED && card_top && obj != card_top) {
				D("%.2f dialog window %u minimized (closing): not Home\n", now_s(), obj);
			} else if (a[0] == WL_WEBOS_SHELL_SURFACE_STATE_MINIMIZED && obj == card_top && n_dialogs > 0) {
				card_under_dialog = 1;
				fprintf(stderr, "xdgshim: %.2f window under a dialog (picker): not Home\n", now_s());
			} else if (a[0] == WL_WEBOS_SHELL_SURFACE_STATE_MINIMIZED) {
				if (!home.since)
					fprintf(stderr, "xdgshim: %.2f window minimized (Home or another app)%s\n",
					        now_s(),
					        cfg.home_close > 0 ? ": the app closes if it stays hidden" : "");
				home.since = now_s();
				home.raised = 0;
				home.obj = obj;
			} else {
				if (home.since)
					fprintf(stderr, "xdgshim: %.2f window shown again (state %u)\n", now_s(), a[0]);
				home.since = home.closed_at = 0; /* or the next Home would drop the app at once */
			}
		}
		if (op == WL_WEBOS_SHELL_SURFACE_CLOSE) {
			mb_start(&b, obj, XDG_TOPLEVEL_CLOSE);
			mb_send(&b, &cli);
		}
		return 0;
	case T_XWM:
	case T_XPOS:
	case T_XPOP:
		return 0;
	}
	return 1;
}

int pump(struct side *from, struct side *to, int is_client)
{
	char cbuf[CMSG_SPACE(sizeof(int) * 32)];
	struct iovec iov = {from->buf + from->len, sizeof from->buf - from->len};
	struct msghdr mh = {.msg_iov = &iov, .msg_iovlen = 1, .msg_control = cbuf, .msg_controllen = sizeof cbuf};
	ssize_t r = recvmsg(from->fd, &mh, MSG_CMSG_CLOEXEC);
	if (r <= 0) return r == 0 || errno != EINTR ? -1 : 0;
	for (struct cmsghdr *c = CMSG_FIRSTHDR(&mh); c; c = CMSG_NXTHDR(&mh, c))
		if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
			int n = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
			memcpy(from->fds + from->nfds, CMSG_DATA(c), n * sizeof(int));
			from->nfds += n;
			for (int i = 0; is_client && i < n && wl.ncfdq < 64; i++)
				wl.cfdq[wl.ncfdq++] = dup(((int *)CMSG_DATA(c))[i]);
		}
	from->len += r;
	size_t off = 0;
	while (from->len - off >= 8) {
		uint32_t hdr[2];
		memcpy(hdr, from->buf + off, 8);
		uint32_t size = hdr[1] >> 16;
		if (size < 8) {
			fprintf(stderr, "xdgshim: bad message size\n");
			return -1;
		}
		if (from->len - off < size) break;
		uint32_t msg[16384];
		memcpy(msg, from->buf + off, size);
		/* Signature-aware fd forwarding: the fds at the front of this chunk belong to the messages in
		   it in order, each message taking only what its signature declares (msg_nfds). An fd that
		   arrives before its message stays queued for a later message; it is never handed to an
		   earlier one — the old code attached a whole chunk's fds to the first message it forwarded,
		   so a create_pool fd arriving with a bind was sent with the bind and create_pool reached
		   the compositor without its fd (libwayland-server rejects that). */
		int want = msg_nfds(msg[0], msg[1] & 0xffff, is_client);
		int nf = want <= from->nfds ? want : from->nfds;
		if (want > from->nfds)
			D("message obj %u op %u declares %d fds, only %d queued; forwarding without\n", msg[0],
			  msg[1] & 0xffff, want, from->nfds);
		int mfds[4];
		if (nf > 4) nf = 4; /* the table only ever returns 0 or 1; cap defensively */
		memcpy(mfds, from->fds, nf * sizeof(int));
		int used = wl.fd_used;
		int fwd = is_client ? on_request(msg, size, mfds, nf) : on_event(msg, size, mfds, nf);
		if (fwd)
			out(to, mfds, nf, msg, size);
		else
			for (int i = 0; i < nf; i++) close(mfds[i]);
		/* the matching cfdq dups go with them. create_pool took its own; those of every other message (GPU
		   buffers) used to stay: 64 of them stayed open, and create_pool then mapped a GPU buffer instead of
		   its pool */
		if (is_client) wl.fd_used = used + nf;
		if (nf) {
			memmove(from->fds, from->fds + nf, (from->nfds - nf) * sizeof(int));
			from->nfds -= nf;
		}
		off += size;
	}
	memmove(from->buf, from->buf + off, from->len - off);
	from->len -= off;
	if (from->nfds) D("%d fds held: arrived before the message that consumes them\n", from->nfds);
	if (is_client && !from->len) { /* no partial message left: close only the fds its messages consumed;
		                           an fd for a message still to come stays queued in cfdq */
		for (int i = 0; i < wl.fd_used && i < wl.ncfdq; i++) close(wl.cfdq[i]);
		if (wl.fd_used > wl.ncfdq) wl.fd_used = wl.ncfdq;
		memmove(wl.cfdq, wl.cfdq + wl.fd_used, (wl.ncfdq - wl.fd_used) * sizeof(int));
		wl.ncfdq -= wl.fd_used;
		wl.fd_used = 0;
	}
	return 0;
}

void connect_srv(const char *target)
{
	struct sockaddr_un sa = {.sun_family = AF_UNIX};
	snprintf(sa.sun_path, sizeof sa.sun_path, "%s", target);
	srv.fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (connect(srv.fd, (void *)&sa, sizeof sa) < 0) die("connect compositor");
}

/* XDGSHIM_HOLD=<file> (webOS 3): the app's WebView is another webOS app there (manager/build/manager/atlweb.py), which
 * hides this window while its page is in front. The file is there as long as that is so: not Home. "raise" in it: the
 * page is done and this window comes back, once each time it was hidden. */
static int web_page_in_front(void)
{
	char s[8] = "";
	int fd = cfg.hold_path ? open(cfg.hold_path, O_RDONLY | O_CLOEXEC) : -1;
	if (fd < 0) return 0;
	if (read(fd, s, sizeof s - 1) < 0) s[0] = 0;
	close(fd);
	if (!strncmp(s, "raise", 5) && !home.raised) {
		struct mb b;
		home.raised = 1;
		fprintf(stderr, "xdgshim: %.2f the web page is done: this window comes back\n", now_s());
		mb_start(&b, home.obj, WL_WEBOS_SHELL_SURFACE_SET_STATE);
		mb_u(&b, WL_WEBOS_SHELL_SURFACE_STATE_FULLSCREEN);
		mb_send(&b, &srv);
	}
	return 1;
}

/* Close on Home: when webOS minimizes the window (Home, another app), the Android app is never told (no
 * onPause/onStop): it kept playing sound in the background, and starting it again did nothing, because webOS only
 * asks a running app to come back and nothing raises the ATL window. A window that stays minimized for
 * cfg.home_close seconds gets xdg_toplevel.close, as the close event of webOS does (GTK closes, ATL exits); if the
 * app is still connected 10 s later, xdgshim exits, which drops its Wayland connection. The next start is a fresh one.
 */
void home_check(void)
{
	if (!home.since || cfg.home_close <= 0) return;
	double t = now_s();
	if (!home.closed_at && web_page_in_front()) {
		home.since = t;
		return;
	}
	if (!home.closed_at && t - home.since >= cfg.home_close) {
		struct mb b;
		fprintf(stderr, "xdgshim: %.2f window hidden for %.0f s: closing the app\n", t, t - home.since);
		mb_start(&b, home.obj, XDG_TOPLEVEL_CLOSE);
		mb_send(&b, &cli);
		home.closed_at = t;
	} else if (home.closed_at && t - home.closed_at >= 10) {
		fprintf(stderr, "xdgshim: %.2f the app did not close: dropping its connection\n", t);
		exit(0);
	}
}

void serve(int cfd, const char *target)
{
	if (target) connect_srv(target);
	cli.fd = cfd;
	if (!target) ti_open(); /* phone typing: main (SAM-launched) client only */
	struct pollfd p[3] = {{cli.fd, POLLIN, 0}, {srv.fd, POLLIN, 0}, {ime.ti_fifo, POLLIN, 0}};
	for (;;) {
		if (poll(p, ime.ti_fifo >= 0 ? 3 : 2,
		         dpad_active()       ? 16
		         : ime.enter_hide_at ? 50
		         : ime.tm_idle_at    ? 100
		         : home.since        ? 250
		         : cfg.export_path   ? 250
		         : cfg.import_path   ? 500
		                             : -1) < 0) {
			if (errno == EINTR) continue;
			die("poll");
		}
		dpad_tick();
		tm_idle_check();
		home_check();
		if (p[2].fd >= 0 && (p[2].revents & POLLIN)) ti_fifo_read();
		try_import();
		try_region();
		if (p[0].revents && pump(&cli, &srv, 1) < 0) {
			fprintf(stderr, "xdgshim: client closed\n");
			break;
		}
		if (p[1].revents && pump(&srv, &cli, 0) < 0) {
			fprintf(stderr, "xdgshim: compositor closed\n");
			break;
		}
	}
	ime.ti_on = 0;
	ti_state();
	exit(0);
}
