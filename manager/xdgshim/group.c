/* group.c: XDGSHIM_GROUP=<name> makes the app's toplevel the owner of a webOS surface group <name> with one layer
 * "webview" (z index 1). Another process of the same app (the web engine helper, which renders Android WebViews
 * with LG's own engine) attaches its window to that layer (webos::WebAppWindowBase::AttachToWindowGroup) and is
 * then shown on top of the ATL window; focus_layer/focus_owner move the remote's keys between the two.
 * Protocol (LG's, not public; read from the interface tables in the TV's libwayland-webos-client.so.1):
 *   wl_webos_surface_group_compositor.create_surface_group(new_id, object parent_surface, string name)  op 0
 *   wl_webos_surface_group.create_layer(new_id, string name, int z_index)                               op 0
 * TV 2026-12-02: stacking and focus hand-over work; the layer is always shown full-screen.
 * XDGSHIM_SHOWN=<file>: written ("shown <s>") at the first keyboard enter on the toplevel, i.e. once the compositor
 * shows this window. The engine helper waits for it before it shows its own window: a layer window shown before
 * its owner was on screen ended up under the owner (Zoomi on the TV: its dark ATL window over the page). */
#include "xdgshim.h"

struct group_state grp;

void try_group(void)
{
	struct mb m;
	if (!cfg.group_name || grp.group_id || !grp.comp_name || !wl.reg_id || !wl.main_surf || wl.nspare < 3)
		return;
	uint32_t cid = wl.spare[--wl.nspare], gid = wl.spare[--wl.nspare], lid = wl.spare[--wl.nspare];
	settype(cid, T_GROUP);
	settype(gid, T_GROUP);
	settype(lid, T_GROUP);
	mb_start(&m, wl.reg_id, WL_REGISTRY_BIND);
	mb_u(&m, grp.comp_name);
	mb_s(&m, "wl_webos_surface_group_compositor");
	mb_u(&m, 1);
	mb_u(&m, cid);
	mb_send(&m, &srv);
	mb_start(&m, cid, 0); /* create_surface_group */
	mb_u(&m, gid);
	mb_u(&m, wl.main_surf);
	mb_s(&m, cfg.group_name);
	mb_send(&m, &srv);
	mb_start(&m, gid, 0); /* create_layer */
	mb_u(&m, lid);
	mb_s(&m, "webview");
	mb_u(&m, 1);
	mb_send(&m, &srv);
	grp.comp_id = cid, grp.group_id = gid, grp.layer_id = lid;
	fprintf(stderr, "xdgshim: surface group \"%s\" on wl_surface %u (group %u), layer webview z 1 (%u)\n",
	        cfg.group_name, wl.main_surf, gid, lid);
}

void group_event(uint32_t obj, uint16_t op)
{
	if (obj == grp.group_id)
		fprintf(stderr, "xdgshim: surface group: owner_destroyed\n");
	else if (obj == grp.layer_id)
		fprintf(stderr, "xdgshim: surface group layer: surface_%s\n", op == 0 ? "attached" : "detached");
}

void group_shown(uint32_t surface)
{
	static int done;
	if (done || !cfg.shown_path || !wl.main_surf || surface != wl.main_surf)
		return;
	done = 1;
	FILE *f = fopen(cfg.shown_path, "w");
	if (!f) {
		fprintf(stderr, "xdgshim: %s: %s\n", cfg.shown_path, strerror(errno));
		return;
	}
	fprintf(f, "shown %.2f\n", now_s());
	fclose(f);
	fprintf(stderr, "xdgshim: %.2f window on screen (%s)\n", now_s(), cfg.shown_path);
}
