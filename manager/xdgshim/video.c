/* video.c: hardware video. atlvdec decodes with LG's NDL/Starfish into a video plane below the app window.
 *
 * XDGSHIM_EXPORT=<file>: export the toplevel as a webOS video element (wl_webos_foreign.export_element) and write the
 * window id the compositor assigns to <file>. atlvdec binds the video plane to it and writes
 * <file>.region "sx sy sw sh dx dy dw dh" while a video is shown.
 *
 * The app window has to be transparent over the video. With XDGSHIM_HOLE=clear the runtime's GTK punches that hole
 * itself (GskCompositeNode with CLEAR) and the pixels pass through untouched. Older runtimes can't, so ATL paints the
 * SurfaceView magenta and the shim turns that key colour into the hole (see key_apply), or falls back to a
 * luminance key. XDGSHIM_HOLE=rect clears the whole rect, XDGSHIM_NOHOLE=1 turns the hole off.
 *
 * LG's compositor hides an exported element's plane until its "mute" property is "off" (Chromium's
 * WebOSForeignVideoWindow::SetVisibility does the same). Without that, video decodes and plays but the screen
 * stays black.
 *
 * XDGSHIM_IMPORT=<file>: import a video element window id (from atlvdec) into the toplevel with a punch-through, the
 * way moonlight-tv shows video through its own SDL window. */

#include "xdgshim.h"

struct video_state vid = {.foreign_ver = 1, .exported_ver = 1};

static int key_frame(uint8_t *buf, int stride, int x0, int y0, int x1, int y1);
static void key_apply(uint8_t *buf, int stride, int x0, int y0, int x1, int y1);
static int key_seen(const uint8_t *buf, int stride, int w, int h);
static void key_off(uint8_t *buf, int stride, int w, int h);
static void set_mute(const char *v);

/* a new frame of toplevel `s` in `dst` (sz bytes): XDGSHIM_CLEAR, the video hole while a video plays, and for 2 s
 * after it closes the leftover key colour (see the comments inside) */
void video_frame(struct scs *s, uint8_t *dst, size_t sz)
{
	if (cfg.clear_all)
		memset(dst, 0, sz); /* XDGSHIM_CLEAR=1 (video tests): whole window transparent */
	else if (cfg.hole_clear) {
		/* XDGSHIM_HOLE=clear: GTK already punched the hole, leave the pixels alone. try_region still
		 * tells the compositor where the plane is. */
	} else if (!vid.hole_on && s->surf == vid.export_surf && s->w > 0 && s->h > 0 &&
	           key_seen(dst, s->stride, s->w, s->h))
		key_off(dst, s->stride, s->w, s->h);
	else if (!vid.hole_on && vid.key_grace_until > 0 && s->surf == vid.export_surf && s->w > 0 && s->h > 0) {
		/* the video just closed: the region is gone at once, but ATL stops painting the SurfaceView
		 * magenta a few frames later (on its main thread), which showed as a pink flash. For 2 s, draw
		 * leftover key pixels in the old rect black, like the muted plane. */
		if (now_s() > vid.key_grace_until)
			vid.key_grace_until = 0;
		else {
			int x0 = vid.hole_rect[0] * s->w / 1920, y0 = vid.hole_rect[1] * s->h / 1080;
			int x1 = (vid.hole_rect[0] + vid.hole_rect[2]) * s->w / 1920,
			    y1 = (vid.hole_rect[1] + vid.hole_rect[3]) * s->h / 1080;
			if (x0 < 0) x0 = 0;
			if (y0 < 0) y0 = 0;
			if (x1 > s->w) x1 = s->w;
			if (y1 > s->h) y1 = s->h;
			for (int y = y0; y < y1; y++) {
				uint32_t *row = (uint32_t *)(dst + (size_t)s->stride * y);
				for (int x = x0; x < x1; x++)
					if (row[x] == KEY_PX) row[x] = 0xff000000u;
			}
		}
	} else if (vid.hole_on && s->surf == vid.export_surf && s->w > 0 &&
	           s->h > 0) { /* video hole, plane -> buffer pixels */
		int x0 = vid.hole_rect[0] * s->w / 1920, y0 = vid.hole_rect[1] * s->h / 1080;
		int x1 = (vid.hole_rect[0] + vid.hole_rect[2]) * s->w / 1920,
		    y1 = (vid.hole_rect[1] + vid.hole_rect[3]) * s->h / 1080;
		if (x0 < 0) x0 = 0;
		if (y0 < 0) y0 = 0;
		if (x1 > s->w) x1 = s->w;
		if (y1 > s->h) y1 = s->h;
		if (cfg.hole_rectmode) /* XDGSHIM_HOLE=rect: whole rect transparent (hides the app's controls) */
			for (int y = y0; y < y1 && x1 > x0; y++)
				memset(dst + (size_t)s->stride * y + (size_t)x0 * 4, 0, (size_t)(x1 - x0) * 4);
		else if (key_frame(dst, s->stride, x0, y0, x1, y1)) /* ATL paints the SurfaceView magenta */
			key_apply(dst, s->stride, x0, y0, x1, y1);
		else /* luminance key for runtimes without the magenta SurfaceView: each opaque pixel gets
		      * alpha = max(r, g, b), still valid premultiplied ARGB, so black becomes the hole, white text and
		      * icons stay, and dark scrims fade. (A plain rect hole hid the players' controls.) */
		{
			/* an overlay is visible when more than 1 % of the hole rect has a bright opaque pixel
			 * (controls, text) */
			int over = 0;
			if (cfg.dim_floor > 0 && x1 > x0 && y1 > y0) {
				long n = 0, lim = (long)(x1 - x0) * (y1 - y0) / 100;
				for (int y = y0; y < y1 && !over; y++) {
					const uint32_t *row = (const uint32_t *)(dst + (size_t)s->stride * y);
					for (int x = x0; x < x1; x++) {
						uint32_t v = row[x], r = (v >> 16) & 0xff, g = (v >> 8) & 0xff,
						         bl = v & 0xff;
						uint32_t m = r > g ? r : g;
						if (bl > m) m = bl;
						if ((v >> 24) == 0xff && m > 40 && ++n > lim) {
							over = 1;
							break;
						}
					}
				}
			}
			for (int y = y0; y < y1 && x1 > x0; y++) {
				uint32_t *row = (uint32_t *)(dst + (size_t)s->stride * y);
				for (int x = x0; x < x1; x++) {
					uint32_t v = row[x];
					if ((v >> 24) != 0xff) continue;
					uint32_t r = (v >> 16) & 0xff, g = (v >> 8) & 0xff, bl = v & 0xff,
					         m = r > g ? r : g;
					if (bl > m) m = bl;
					if (over && m < (uint32_t)cfg.dim_floor) m = (uint32_t)cfg.dim_floor;
					row[x] = (m << 24) | (v & 0xffffff);
				}
			}
		}
	}
}

/* Magenta key: ATL paints the SurfaceView of a hardware-decoded video opaque #ff00ff (KEY_PX), so anything the app
 * drew below it is gone, as on Android, and anything drawn over it is a known mix P = (1-a)*K + a*C. For a grey
 * overlay C = (c,c,c): g = a*c and r - g = b - g = (1-a)*255, so a = 255 - (r - g) and the premultiplied overlay is
 * (a; g, g, g). Black scrims dim the video, white text stays and antialiased edges blend. Pixels with r != b
 * (coloured UI such as a red progress bar) stay opaque, and grey app pixels (r = g = b) give a = 255.
 *
 * is_key_mix: the key itself, or the key under a translucent grey overlay (r = b, g lower). A player with a
 * full-screen scrim never shows a pure key pixel, and treating that as "no key" tinted the video purple. */
static int is_key_mix(uint32_t v)
{
	if ((v >> 24) != 0xff) return 0;
	int r = (v >> 16) & 0xff, g = (v >> 8) & 0xff, b = v & 0xff;
	int d = r - b;
	return d >= -3 && d <= 3 && ((r + b) >> 1) - g >= 8;
}

static int key_frame(uint8_t *buf, int stride, int x0, int y0, int x1, int y1)
{
	if (x1 <= x0 || y1 <= y0) return 0;
	long n = 0, lim = (long)(x1 - x0) * (y1 - y0) / 200 + 1; /* 0.5 % of the rect: a sample grid is enough */
	long mix = 0, samples = 0;
	for (int y = y0; y < y1; y += 4) {
		const uint32_t *row = (const uint32_t *)(buf + (size_t)stride * y);
		for (int x = x0; x < x1; x += 4) {
			samples++;
			if (row[x] == KEY_PX && ++n * 16 >= lim) return 1;
			if (is_key_mix(row[x])) mix++;
		}
	}
	/* no pure key pixel: a scrim over the whole SurfaceView mixes nearly every pixel, while app content that
	 * just happens to be purple-ish covers far less */
	return samples > 0 && mix * 4 >= samples * 3;
}

static void key_apply(uint8_t *buf, int stride, int x0, int y0, int x1, int y1)
{
	for (int y = y0; y < y1; y++) {
		uint32_t *row = (uint32_t *)(buf + (size_t)stride * y);
		for (int x = x0; x < x1; x++) {
			uint32_t v = row[x];
			if ((v >> 24) != 0xff) continue;
			int r = (v >> 16) & 0xff, g = (v >> 8) & 0xff, b = v & 0xff;
			int d = r - b;
			if (d < -3 || d > 3 || r < g) continue; /* not a mix with the key: opaque app pixel */
			int a = 255 - (((r + b) >> 1) - g);
			if (a >= 255) continue; /* grey: unchanged */
			if (a <= 0) {
				row[x] = 0;
				continue;
			} /* the key itself: hole */
			if (g > a) g = a;
			row[x] = ((uint32_t)a << 24) | ((uint32_t)g << 16) | ((uint32_t)g << 8) | (uint32_t)g;
		}
	}
}

/* the video element's "mute" property: "off" shows the plane, "on" hides it */
static void set_mute(const char *v)
{
	struct mb m;
	if (!vid.exported_id || cfg.no_unmute)
		return; /* LSM accepts set_property on a v1 binding too (cnrun.c binds v1) */
	mb_start(&m, vid.exported_id, WL_WEBOS_EXPORTED_SET_PROPERTY); /* since version 2 */
	mb_s(&m, "mute");
	mb_s(&m, v);
	mb_send(&m, &srv);
	fprintf(stderr, "xdgshim: exported %u: set_property mute=%s\n", vid.exported_id, v);
}

void try_export(void)
{
	struct mb m;
	if (!cfg.export_path || vid.exported_id || !vid.foreign_name || !wl.reg_id || !wl.comp_id || !wl.main_surf ||
	    wl.nspare < 3)
		return;
	uint32_t fid = wl.spare[--wl.nspare], eid = wl.spare[--wl.nspare], rid = wl.spare[--wl.nspare];
	settype(fid, T_FOREIGN);
	settype(eid, T_EXPORTED);
	settype(rid, T_NONE);
	uint32_t bv = vid.foreign_ver >= 2
	                  ? 2
	                  : 1; /* v2: set_property("mute", "off") (the video plane stays hidden while muted) */
	mb_start(&m, wl.reg_id, WL_REGISTRY_BIND);
	mb_u(&m, vid.foreign_name);
	mb_s(&m, "wl_webos_foreign");
	mb_u(&m, bv);
	mb_u(&m, fid);
	mb_send(&m, &srv);
	vid.exported_ver = bv;
	mb_start(&m, fid, WL_WEBOS_FOREIGN_EXPORT_ELEMENT);
	mb_u(&m, eid);
	mb_u(&m, wl.main_surf);
	mb_u(&m, cfg.export_type);
	mb_send(&m, &srv);
	mb_start(&m, wl.comp_id, WL_COMPOSITOR_CREATE_REGION);
	mb_u(&m, rid);
	mb_send(&m, &srv);
	mb_start(&m, rid, WL_REGION_ADD);
	mb_u(&m, 0);
	mb_u(&m, 0);
	mb_u(&m, cfg.w);
	mb_u(&m, cfg.h);
	mb_send(&m, &srv);
	mb_start(&m, eid, WL_WEBOS_EXPORTED_SET_EXPORTED_WINDOW);
	mb_u(&m, rid);
	mb_u(&m, rid);
	mb_send(&m, &srv);
	vid.exported_id = eid;
	vid.export_surf = wl.main_surf;
	fprintf(stderr, "xdgshim: exported wl_surface %u as webOS element type %u (foreign %u v%u, exported %u)\n",
	        wl.main_surf, cfg.export_type, fid, bv, eid);
}

/* <export file>.region "sx sy sw sh dx dy dw dh" (atlvdec: NDL's SDL_webOSSetExportedWindow for the exported ATL
   window) -> set_exported_window(source, destination) with two temporary regions (ids back to the pool on delete_id) */
void try_region(void)
{
	static double last;
	static char prev[128];
	struct mb m;
	if (!cfg.export_path || !vid.exported_id || !wl.comp_id || now_s() - last < 0.25) return;
	last = now_s();
	char path[512], b[128] = "";
	snprintf(path, sizeof path, "%s.region", cfg.export_path);
	FILE *f = fopen(path, "r");
	if (!f) {
		if (vid.hole_on) {
			vid.hole_on = 0;
			prev[0] = 0;
			vid.key_grace_until = now_s() + 2.0;
			set_mute("on");
			fprintf(stderr, "xdgshim: video region gone: hole closed\n");
			struct scs *hs = sc_find(vid.export_surf);
			if (hs) sc_refresh(hs);
		}
		return;
	}
	if (!fgets(b, sizeof b, f)) b[0] = 0;
	fclose(f);
	int r[8];
	if (!strcmp(b, prev) ||
	    sscanf(b, "%d %d %d %d %d %d %d %d", &r[0], &r[1], &r[2], &r[3], &r[4], &r[5], &r[6], &r[7]) != 8 ||
	    wl.nspare < 2)
		return;
	snprintf(prev, sizeof prev, "%s", b);
	uint32_t rid[2];
	rid[0] = wl.spare[--wl.nspare];
	rid[1] = wl.spare[--wl.nspare];
	for (int i = 0; i < 2; i++) {
		settype(rid[i], T_BACK);
		mb_start(&m, wl.comp_id, WL_COMPOSITOR_CREATE_REGION);
		mb_u(&m, rid[i]);
		mb_send(&m, &srv);
		mb_start(&m, rid[i], WL_REGION_ADD);
		mb_u(&m, r[4 * i]);
		mb_u(&m, r[4 * i + 1]);
		mb_u(&m, r[4 * i + 2]);
		mb_u(&m, r[4 * i + 3]);
		mb_send(&m, &srv);
	}
	mb_start(&m, vid.exported_id, WL_WEBOS_EXPORTED_SET_EXPORTED_WINDOW);
	mb_u(&m, rid[0]);
	mb_u(&m, rid[1]);
	mb_send(&m, &srv);
	for (int i = 0; i < 2; i++) {
		mb_start(&m, rid[i], WL_REGION_DESTROY);
		mb_send(&m, &srv);
	}
	set_mute("off");
	if (!cfg.no_hole) {
		memcpy(vid.hole_rect, r + 4, sizeof vid.hole_rect);
		vid.hole_on = 1;
		fprintf(stderr, "xdgshim: video hole %d,%d %dx%d (plane)\n", r[4], r[5], r[6], r[7]);
		sc_wake(sc_find(vid.export_surf));
	}
	fprintf(stderr, "xdgshim: exported window region src %d,%d %dx%d dst %d,%d %dx%d\n", r[0], r[1], r[2], r[3],
	        r[4], r[5], r[6], r[7]);
}

void try_import(void)
{
	static double last;
	struct mb m;
	if (!cfg.import_path || !wl.reg_id || !vid.foreign_name || !wl.main_surf || now_s() - last < 0.5) return;
	last = now_s();
	char wid[128] = "";
	FILE *f = fopen(cfg.import_path, "r");
	if (!f) return;
	if (!fgets(wid, sizeof wid, f)) wid[0] = 0;
	fclose(f);
	wid[strcspn(wid, "\r\n")] = 0;
	if (!wid[0] || !strcmp(wid, vid.imported_wid)) return;
	if (wl.nspare < (vid.foreign_id ? 1 : 2)) return;
	if (!vid.foreign_id) {
		vid.foreign_id = wl.spare[--wl.nspare];
		settype(vid.foreign_id, T_FOREIGN);
		mb_start(&m, wl.reg_id, WL_REGISTRY_BIND);
		mb_u(&m, vid.foreign_name);
		mb_s(&m, "wl_webos_foreign");
		mb_u(&m, 1);
		mb_u(&m, vid.foreign_id);
		mb_send(&m, &srv);
	}
	if (vid.imported_id) {
		mb_start(&m, vid.imported_id, WL_WEBOS_IMPORTED_DETACH_PUNCHTHROUGH);
		mb_send(&m, &srv);
		mb_start(&m, vid.imported_id, WL_WEBOS_IMPORTED_DESTROY);
		mb_send(&m, &srv);
	}
	vid.imported_id = wl.spare[--wl.nspare];
	settype(vid.imported_id, T_IMPORTED);
	snprintf(vid.imported_wid, sizeof vid.imported_wid, "%s", wid);
	mb_start(&m, vid.foreign_id, WL_WEBOS_FOREIGN_IMPORT_ELEMENT); /* (id, window_id, 0 = VIDEO_OBJECT) */
	mb_u(&m, vid.imported_id);
	mb_s(&m, wid);
	mb_u(&m, 0);
	mb_send(&m, &srv);
	const char *ctx = getenv("XDGSHIM_PUNCH_CTX");
	mb_start(&m, vid.imported_id, WL_WEBOS_IMPORTED_ATTACH_PUNCHTHROUGH);
	mb_s(&m, ctx ? ctx : "");
	mb_send(&m, &srv);
	if (getenv("XDGSHIM_IMPORT_SURFACE")) {
		mb_start(&m, vid.imported_id, WL_WEBOS_IMPORTED_ATTACH_SURFACE);
		mb_u(&m, wl.main_surf);
		mb_send(&m, &srv);
	}
	fprintf(stderr, "xdgshim: imported video element %s into wl_surface %u (imported %u), punch-through attached\n",
	        wid, wl.main_surf, vid.imported_id);
}

/* No hole yet, but ATL already paints the key colour: the stream is starting (the hole opens seconds later, once
 * the picture is placed) or has just ended. Draw the key black and its grey mixes as the overlay over black, as
 * over a muted plane; otherwise a purple flash shows. */
static int key_seen(const uint8_t *buf, int stride, int w, int h)
{
	for (int y = 4; y < h; y += 8) {
		const uint32_t *row = (const uint32_t *)(buf + (size_t)stride * y);
		for (int x = 4; x < w; x += 8)
			if (row[x] == KEY_PX) return 1;
	}
	return 0;
}

static void key_off(uint8_t *buf, int stride, int w, int h)
{
	for (int y = 0; y < h; y++) {
		uint32_t *row = (uint32_t *)(buf + (size_t)stride * y);
		for (int x = 0; x < w; x++) {
			uint32_t v = row[x];
			if (v == KEY_PX) {
				row[x] = 0xff000000u;
				continue;
			}
			if (!is_key_mix(v)) continue;
			int g = (v >> 8) & 0xff;
			row[x] = 0xff000000u | ((uint32_t)g << 16) | ((uint32_t)g << 8) | (uint32_t)g;
		}
	}
}
