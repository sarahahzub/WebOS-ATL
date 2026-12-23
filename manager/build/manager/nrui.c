/* nrui: the TV window of ATL WebOS (no root). Shows the address (and its QR code, run/qr.png) and PIN of the manager's
 * web page (nrmgr.py), its latest status line and the installed Android apps with their icons; refreshes every 2 s. Runs on the ATL runtime's
 * GTK 4 (rt/AppRun with ATL_EXEC). An app's tile opens it: the remote's arrows move the focus and OK opens, or the
 * pointer clicks it; once webOS says it is opening, the manager closes (on a 1.2 GB TV the two runtimes together leave
 * too little memory).
 * Top right, the status lights: what works on this TV, as nrmgr found it from real tests and the apps' own runs
 * (run/tvstatus.txt; green ok, amber works with a fallback, red failed, grey not tested yet). "Check again" makes
 * run/recheck: nrmgr runs the GPU test again and reads the logs, then removes it.
 * Usage: nrui <manager app folder> */
#include <gtk/gtk.h>
#include <string.h>

static const char *dir;
static GtkWidget *url_l, *pin_l, *status_l, *grid, *empty_l, *count_l, *qr_p;
static char *last_apps, *last_url;
static gboolean opening; /* an app is being opened: its line stays until the window closes */
static gint64 note_until; /* a refusal to open an app stays on the status line until then (monotonic us) */
#define NLIGHTS 6
static GtkWidget *pill[NLIGHTS], *pill_l[NLIGHTS], *pill_i[NLIGHTS], *sum_l, *again_b, *again_l;
static int pill_state[NLIGHTS]; /* 0 none, 1 ok, 2 warn, 3 bad */
static gboolean checking;
/* webOS hides the Magic Remote's pointer while the arrows are used and shows it again when the remote moves; until
 * then, a motion event at the hidden pointer's spot must not take the focus back from the arrows */
static gboolean keys_lead;
static double ptr_x = -1, ptr_y = -1, key_x = -1, key_y = -1;
static int up_from; /* the tile Up left for Check again: Down goes back to it */
static guint last_keyval;

/* a tile gets the focus through the flow box's own focus path, which also moves its cursor: the arrows go on from the
 * flow box's cursor, and with the focus given to a tile directly (gtk_widget_grab_focus, gtk_window_set_focus) the
 * cursor stayed unset and every arrow was swallowed */
static void focus_tile(GtkFlowBoxChild *c)
{
	if (c && !gtk_widget_has_focus(GTK_WIDGET(c)) && !gtk_widget_child_focus(GTK_WIDGET(c), GTK_DIR_TAB_FORWARD))
		gtk_widget_grab_focus(GTK_WIDGET(c));
}

static char *read_run(const char *name)
{
	char *p = g_build_filename(dir, "run", name, NULL), *s = NULL;
	g_file_get_contents(p, &s, NULL, NULL);
	g_free(p);
	if (s)
		g_strstrip(s);
	return s;
}

/* a string value from <app_dir>/appinfo.json (flat "key": "value"), or NULL */
static char *appinfo_str(const char *app_dir, const char *key)
{
	char *p = g_build_filename(app_dir, "appinfo.json", NULL), *s = NULL, *t = NULL;
	char *q = g_strdup_printf("\"%s\"", key);
	if (g_file_get_contents(p, &s, NULL, NULL)) {
		char *k = strstr(s, q);
		if (k && (k = strchr(k + strlen(q), ':')) && (k = strchr(k, '"'))) {
			char *e = strchr(k + 1, '"');
			if (e)
				t = g_strndup(k + 1, e - k - 1);
		}
	}
	g_free(q);
	g_free(s);
	g_free(p);
	return t;
}

static char *app_title(const char *app_dir, const char *id)
{
	char *t = appinfo_str(app_dir, "title");
	return t ? t : g_strdup(id);
}

/* the page address, all in one style (the scheme and port included) */
static void set_url(const char *u)
{
	gtk_label_set_text(GTK_LABEL(url_l), u ? u : "starting...");
}

static GtkWidget *label(const char *text, const char *cls)
{
	GtkWidget *l = gtk_label_new(text);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	if (cls)
		gtk_widget_add_css_class(l, cls);
	return l;
}

static GtkWidget *picture(const char *path, int size)
{
	GtkWidget *p = gtk_image_new_from_file(path);
	gtk_image_set_pixel_size(GTK_IMAGE(p), size);
	return p;
}

static int by_title(gconstpointer a, gconstpointer b)
{
	return g_ascii_strcasecmp(*(const char **)a, *(const char **)b);
}

static void rebuild_grid(void)
{
	char *apps = g_path_get_dirname(dir);
	GDir *d = g_dir_open(apps, 0, NULL);
	const char *n;
	GPtrArray *ids = g_ptr_array_new_with_free_func(g_free);
	while (d && (n = g_dir_read_name(d)))
		if (g_str_has_prefix(n, "io.github.sarahahzub.webosatl.app.")) {
			char *ad = g_build_filename(apps, n, NULL), *t = app_title(ad, n);
			g_ptr_array_add(ids, g_strdup_printf("%s\t%s", t, n)); /* "title<TAB>id", sorted by title */
			g_free(t);
			g_free(ad);
		}
	if (d)
		g_dir_close(d);
	g_ptr_array_sort(ids, by_title);
	GString *key = g_string_new(NULL);
	for (guint i = 0; i < ids->len; i++)
		g_string_append_printf(key, "%s;", (char *)g_ptr_array_index(ids, i));
	if (!last_apps || strcmp(last_apps, key->str)) {
		g_free(last_apps);
		last_apps = g_strdup(key->str);
		GtkWidget *c;
		gboolean had_focus = gtk_widget_get_focus_child(grid) != NULL;
		while ((c = gtk_widget_get_first_child(grid)))
			gtk_flow_box_remove(GTK_FLOW_BOX(grid), c);
		for (guint i = 0; i < ids->len; i++) {
			const char *id = strchr(g_ptr_array_index(ids, i), '\t') + 1;
			char *ad = g_build_filename(apps, id, NULL), *icon = g_build_filename(ad, "icon.png", NULL);
			char *title = app_title(ad, id);
			GtkWidget *tile = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
			gtk_widget_add_css_class(tile, "tile");
			g_object_set_data_full(G_OBJECT(tile), "appid", g_strdup(id), g_free);
			g_object_set_data_full(G_OBJECT(tile), "title", g_strdup(title), g_free);
			gtk_box_append(GTK_BOX(tile), picture(icon, 128));
			GtkWidget *t = gtk_label_new(title);
			gtk_label_set_ellipsize(GTK_LABEL(t), PANGO_ELLIPSIZE_END);
			gtk_label_set_max_width_chars(GTK_LABEL(t), 10);
			gtk_widget_add_css_class(t, "tilet");
			gtk_box_append(GTK_BOX(tile), t);
			gtk_flow_box_append(GTK_FLOW_BOX(grid), tile);
			g_free(title);
			g_free(icon);
			g_free(ad);
		}
		if (had_focus) /* the focused tile went with the old ones: the remote starts on the first again */
			focus_tile(gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(grid), 0));
		gtk_widget_set_visible(empty_l, ids->len == 0);
		char *cnt = g_strdup_printf("%u", ids->len);
		gtk_label_set_text(GTK_LABEL(count_l), cnt);
		g_free(cnt);
	}
	g_string_free(key, TRUE);
	g_ptr_array_unref(ids);
	g_free(apps);
}

/* the light's mark: a filled circle with a tick (ok), "!" (works with a fallback), a cross (failed), a dash (not
 * tested yet); drawn, so it does not depend on the TV's fonts */
static void draw_mark(GtkDrawingArea *a, cairo_t *cr, int w, int h, gpointer data)
{
	int st = pill_state[GPOINTER_TO_INT(data)];
	static const double fill[4][3] = {{0.42, 0.46, 0.52}, {0.24, 0.86, 0.52}, {0.96, 0.73, 0.26}, {1.0, 0.42, 0.42}};
	double r = MIN(w, h) / 2.0, cx = w / 2.0, cy = h / 2.0;
	cairo_set_source_rgb(cr, fill[st][0], fill[st][1], fill[st][2]);
	cairo_arc(cr, cx, cy, r, 0, 2 * G_PI);
	cairo_fill(cr);
	cairo_set_source_rgb(cr, 0.05, 0.08, 0.07);
	cairo_set_line_width(cr, r * 0.24);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
	double u = r / 11.0;
	if (st == 1) {
		cairo_move_to(cr, cx - 5 * u, cy + 0.5 * u);
		cairo_line_to(cr, cx - 1.8 * u, cy + 3.7 * u);
		cairo_line_to(cr, cx + 5 * u, cy - 3 * u);
	} else if (st == 3) {
		cairo_move_to(cr, cx - 3.5 * u, cy - 3.5 * u);
		cairo_line_to(cr, cx + 3.5 * u, cy + 3.5 * u);
		cairo_move_to(cr, cx + 3.5 * u, cy - 3.5 * u);
		cairo_line_to(cr, cx - 3.5 * u, cy + 3.5 * u);
	} else if (st == 2) {
		cairo_move_to(cr, cx, cy - 5 * u);
		cairo_line_to(cr, cx, cy + 1 * u);
		cairo_stroke(cr);
		cairo_arc(cr, cx, cy + 4.6 * u, 1.4 * u, 0, 2 * G_PI);
		cairo_fill(cr);
		return;
	} else {
		cairo_move_to(cr, cx - 4 * u, cy);
		cairo_line_to(cr, cx + 4 * u, cy);
	}
	cairo_stroke(cr);
}

/* run/tvstatus.txt: six "<ok|warn|bad|none>\t<label>\t<detail>" lines and "line\t<summary>" */
static void refresh_lights(void)
{
	char *t = read_run("tvstatus.txt"), *rc = g_build_filename(dir, "run", "recheck", NULL);
	gboolean pending = g_file_test(rc, G_FILE_TEST_EXISTS);
	g_free(rc);
	if (checking && !pending) {
		checking = FALSE;
		gtk_label_set_text(GTK_LABEL(again_l), "Check again");
		gtk_widget_set_sensitive(again_b, TRUE);
	}
	if (!t)
		return;
	char **lines = g_strsplit(t, "\n", -1);
	int n = 0;
	for (int i = 0; lines[i]; i++) {
		char **f = g_strsplit(lines[i], "\t", 3);
		if (f[0] && f[1] && !strcmp(f[0], "line")) {
			gtk_label_set_text(GTK_LABEL(sum_l), checking ? "Checking\u2026" : f[1]);
		} else if (f[0] && f[1] && n < NLIGHTS) {
			int st = !strcmp(f[0], "ok") ? 1 : !strcmp(f[0], "warn") ? 2 : !strcmp(f[0], "bad") ? 3 : 0;
			static const char *cls[4] = {"none", "ok", "warn", "bad"};
			/* only what changed: a class taken off and put back restyled and redrew the window every 2 s */
			if (st != pill_state[n] || !gtk_widget_has_css_class(pill[n], cls[st])) {
				for (int c = 0; c < 4; c++)
					if (c != st)
						gtk_widget_remove_css_class(pill[n], cls[c]);
				gtk_widget_add_css_class(pill[n], cls[st]);
			}
			gtk_label_set_text(GTK_LABEL(pill_l[n]), f[1]);
			const char *tip = gtk_widget_get_tooltip_text(pill[n]);
			if (g_strcmp0(tip, f[2]))
				gtk_widget_set_tooltip_text(pill[n], f[2]);
			if (st != pill_state[n]) {
				pill_state[n] = st;
				gtk_widget_queue_draw(pill_i[n]);
			}
			n++;
		}
		g_strfreev(f);
	}
	g_strfreev(lines);
	g_free(t);
}

static void on_again(GtkButton *b, gpointer data)
{
	char *p = g_build_filename(dir, "run", "recheck", NULL);
	if (g_file_set_contents(p, "", 0, NULL)) {
		checking = TRUE;
		gtk_label_set_text(GTK_LABEL(again_l), "Checking\u2026");
		gtk_label_set_text(GTK_LABEL(sum_l), "Checking\u2026");
		gtk_widget_set_sensitive(again_b, FALSE);
	}
	g_free(p);
}

/* the arrow of "Check again" */
static void draw_again(GtkDrawingArea *a, cairo_t *cr, int w, int h, gpointer data)
{
	double s = MIN(w, h) / 24.0;
	cairo_scale(cr, s, s);
	cairo_set_source_rgb(cr, 0.91, 0.93, 0.95);
	cairo_set_line_width(cr, 2.4);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
	cairo_arc(cr, 12, 12, 8, 0.25 * G_PI, 1.75 * G_PI); /* open at the top right */
	cairo_stroke(cr);
	cairo_move_to(cr, 20, 4);
	cairo_line_to(cr, 20, 9);
	cairo_line_to(cr, 15, 9);
	cairo_stroke(cr);
}

/* the pointer (LG's Magic Remote) moves the focus ring with it, as webOS's own screens do: the tile under the
 * pointer becomes the focused one, so OK and the arrows go on from where the pointer is */
static void on_grid_motion(GtkEventControllerMotion *m, double x, double y, gpointer data)
{
	if (!keys_lead)
		focus_tile(gtk_flow_box_get_child_at_pos(GTK_FLOW_BOX(grid), (int)x, (int)y));
}

static void on_again_enter(GtkEventControllerMotion *m, double x, double y, gpointer data)
{
	if (!keys_lead && gtk_widget_get_sensitive(again_b))
		gtk_widget_grab_focus(again_b);
}

/* the whole window, before the tiles' handlers: after a key the pointer leads again once it has moved 24 px from
 * where it was (or, if it had not been seen, from where it shows up first) */
static void on_win_motion(GtkEventControllerMotion *m, double x, double y, gpointer data)
{
	if (keys_lead) {
		if (key_x < 0) {
			key_x = x;
			key_y = y;
		} else if ((x > key_x ? x - key_x : key_x - x) + (y > key_y ? y - key_y : key_y - y) >= 24)
			keys_lead = FALSE;
	}
	ptr_x = x;
	ptr_y = y;
}

/* an arrow past the edge of the tiles: Up goes to Check again (top right, too far aside for GTK's own search),
 * the others keep the focus where it is, without the error bell. The key decides, not dir: GtkFlowBox reports Up
 * from the top row as GTK_DIR_DOWN (it has counted the step down to 0 before it picks the direction) */
static gboolean on_grid_keynav_failed(GtkWidget *w, GtkDirectionType dir, gpointer data)
{
	if ((last_keyval == GDK_KEY_Up || last_keyval == GDK_KEY_KP_Up) && gtk_widget_get_sensitive(again_b)) {
		GtkWidget *c = gtk_widget_get_focus_child(grid);
		up_from = c ? gtk_flow_box_child_get_index(GTK_FLOW_BOX_CHILD(c)) : 0;
		gtk_widget_grab_focus(again_b);
	}
	return TRUE;
}

static GtkWidget *status_block(void)
{
	GtkWidget *sec = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
	gtk_widget_set_size_request(sec, 800, -1);
	gtk_widget_set_valign(sec, GTK_ALIGN_CENTER);
	GtkWidget *g = gtk_grid_new();
	gtk_grid_set_column_homogeneous(GTK_GRID(g), TRUE);
	gtk_grid_set_row_homogeneous(GTK_GRID(g), TRUE);
	gtk_grid_set_column_spacing(GTK_GRID(g), 10);
	gtk_grid_set_row_spacing(GTK_GRID(g), 10);
	static const char *start[NLIGHTS] = {"Screen on GPU", "Skia on GPU", "HW video", "App sound", "A/V pipeline", "Dolby passthrough"};
	for (int i = 0; i < NLIGHTS; i++) {
		pill[i] = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
		gtk_widget_add_css_class(pill[i], "pill");
		gtk_widget_add_css_class(pill[i], "none");
		pill_i[i] = gtk_drawing_area_new();
		gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(pill_i[i]), 22);
		gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(pill_i[i]), 22);
		gtk_widget_set_valign(pill_i[i], GTK_ALIGN_CENTER);
		gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(pill_i[i]), draw_mark, GINT_TO_POINTER(i), NULL);
		gtk_box_append(GTK_BOX(pill[i]), pill_i[i]);
		pill_l[i] = label(start[i], "pillt");
		gtk_label_set_ellipsize(GTK_LABEL(pill_l[i]), PANGO_ELLIPSIZE_END);
		gtk_widget_set_hexpand(pill_l[i], TRUE);
		gtk_widget_set_valign(pill_l[i], GTK_ALIGN_CENTER);
		gtk_box_append(GTK_BOX(pill[i]), pill_l[i]);
		gtk_grid_attach(GTK_GRID(g), pill[i], i % 3, i / 3, 1, 1);
	}
	gtk_box_append(GTK_BOX(sec), g);
	GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 20);
	sum_l = label("Checking\u2026", "sline");
	gtk_label_set_ellipsize(GTK_LABEL(sum_l), PANGO_ELLIPSIZE_END);
	gtk_widget_set_hexpand(sum_l, TRUE);
	gtk_widget_set_valign(sum_l, GTK_ALIGN_CENTER);
	gtk_box_append(GTK_BOX(row), sum_l);
	again_b = gtk_button_new();
	gtk_widget_add_css_class(again_b, "again");
	GtkWidget *bc = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
	GtkWidget *ai = gtk_drawing_area_new();
	gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(ai), 22);
	gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(ai), 22);
	gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(ai), draw_again, NULL, NULL);
	gtk_widget_set_valign(ai, GTK_ALIGN_CENTER);
	gtk_box_append(GTK_BOX(bc), ai);
	again_l = gtk_label_new("Check again");
	gtk_box_append(GTK_BOX(bc), again_l);
	gtk_button_set_child(GTK_BUTTON(again_b), bc);
	g_signal_connect(again_b, "clicked", G_CALLBACK(on_again), NULL);
	GtkEventController *am = gtk_event_controller_motion_new();
	g_signal_connect(am, "enter", G_CALLBACK(on_again_enter), NULL);
	gtk_widget_add_controller(again_b, am);
	gtk_box_append(GTK_BOX(row), again_b);
	gtk_box_append(GTK_BOX(sec), row);
	return sec;
}

static gboolean refresh(gpointer data)
{
	char *u = read_run("url"), *p = read_run("pin"), *st = read_run("status.txt");
	set_url(u);
	if (u && g_strcmp0(u, last_url)) { /* nrmgr writes run/qr.png before run/url: a new address, a new code */
		char *q = g_build_filename(dir, "run", "qr.png", NULL);
		if (g_file_test(q, G_FILE_TEST_EXISTS)) { /* not there yet (url left from the last run): next refresh */
			gtk_picture_set_filename(GTK_PICTURE(qr_p), q);
			gtk_widget_set_visible(qr_p, TRUE);
			g_free(last_url);
			last_url = g_strdup(u);
		}
		g_free(q);
	}
	gtk_label_set_text(GTK_LABEL(pin_l), p ? p : "----");
	const char *last = st ? strrchr(st, '\n') : NULL;
	if (!opening && g_get_monotonic_time() >= note_until)
		gtk_label_set_text(GTK_LABEL(status_l), last ? last + 1 : (st ? st : ""));
	rebuild_grid();
	refresh_lights();
	g_free(u);
	g_free(p);
	g_free(st);
	return G_SOURCE_CONTINUE;
}

static GApplication *the_app;

static gboolean quit_later(gpointer data)
{
	g_application_quit(the_app);
	return G_SOURCE_REMOVE;
}

/* webOS's answer to the launch: the window closes once the app is opening (on a 1.2 GB TV the manager's runtime and
 * the app's together leave too little memory); a refusal stays on screen */
static void launched(GObject *src, GAsyncResult *res, gpointer data)
{
	char *title = data, *out = NULL;
	GError *err = NULL;
	g_subprocess_communicate_utf8_finish(G_SUBPROCESS(src), res, &out, NULL, &err);
	g_print("open %s: %s\n", title, out ? out : (err ? err->message : "?"));
	if (out && (strstr(out, "\"returnValue\": true") || strstr(out, "\"returnValue\":true"))) {
		g_print("%s is open, closing\n", title); /* bin/run.sh: a close on purpose */
		g_timeout_add(1500, quit_later, NULL);
	} else {
		char *why = out ? strstr(out, "\"errorText\"") : NULL, *m;
		if (why && (why = strchr(why + 11, '"')))
			m = g_strdup_printf("%s did not open (%.*s). Open it from the home screen.", title, (int)strcspn(why + 1, "\""), why + 1);
		else
			m = g_strdup_printf("%s did not open. Open it from the home screen.", title);
		gtk_label_set_text(GTK_LABEL(status_l), m);
		g_free(m);
		opening = FALSE;
		note_until = g_get_monotonic_time() + 8 * G_USEC_PER_SEC;
	}
	g_free(out);
	g_clear_error(&err);
	g_free(title);
}

/* OK or a click on an app's tile: webOS's application manager opens it, as its home screen icon does */
static void on_tile(GtkFlowBox *box, GtkFlowBoxChild *child, gpointer data)
{
	GtkWidget *tile = gtk_flow_box_child_get_child(child);
	const char *id = g_object_get_data(G_OBJECT(tile), "appid"), *title = g_object_get_data(G_OBJECT(tile), "title");
	if (!id || opening)
		return;
	char *payload = g_strdup_printf("{\"id\":\"%s\"}", id);
	GError *err = NULL;
	g_print("open %s\n", id);
	GSubprocess *p = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_MERGE, &err, "luna-send-pub", "-n", "1",
	                                  "-w", "10000", "luna://com.webos.applicationManager/launch", payload, NULL);
	if (p) {
		char *m = g_strdup_printf("Opening %s\u2026", title ? title : id);
		gtk_label_set_text(GTK_LABEL(status_l), m);
		g_free(m);
		opening = TRUE;
		g_subprocess_communicate_utf8_async(p, NULL, NULL, launched, g_strdup(title ? title : id));
		g_object_unref(p);
	} else {
		g_print("open %s: %s\n", id, err->message);
		gtk_label_set_text(GTK_LABEL(status_l), "Could not open the app from here: open it from the home screen.");
		g_error_free(err);
	}
	g_free(payload);
}

static gboolean on_key(GtkEventControllerKey *ctl, guint keyval, guint keycode, GdkModifierType state, gpointer data)
{
	(void)ctl;
	(void)state;
	/* LG remote keys (TV /usr/share/X11/xkb/keycodes/lg): Back is
	 * <IR_KEY_BACK> = 420 (evdev 412), keysym 0x01200003 (Qt::Key_webOS_Back);
	 * Exit is <IR_KEY_EXIT> = 182 (evdev 174), keysym 0x01200001. GTK reports
	 * hardware keycodes as evdev+8. Keep the standard Linux Back (evdev 158
	 * -> 166) and GDK Back/Escape for keyboards. The window's own hint already
	 * promises Back closes it. */
	g_print("key (keyval=0x%x keycode=%u)\n", keyval, keycode);
	keys_lead = TRUE;
	last_keyval = keyval;
	key_x = ptr_x;
	key_y = ptr_y;
	if ((keyval == GDK_KEY_Down || keyval == GDK_KEY_KP_Down) && gtk_widget_has_focus(again_b)) {
		GtkFlowBoxChild *c = gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(grid), up_from);
		focus_tile(c ? c : gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(grid), 0));
		return TRUE;
	}
	if (keycode == 420 || keycode == 166 || keycode == 182 || keyval == 0x01200003 || keyval == 0x01200001 || keyval == GDK_KEY_Escape || keyval == GDK_KEY_Back) {
		g_print("back/exit key (keyval=0x%x keycode=%u), closing\n", keyval, keycode);
		g_application_quit(G_APPLICATION(data));
		return TRUE;
	}
	return FALSE;
}

static void activate(GtkApplication *app, gpointer data)
{
	GtkCssProvider *css = gtk_css_provider_new();
	gtk_css_provider_load_from_string(css,
	    /* a linear, not a radial gradient: GTK draws the window on the CPU (cairo) and on webOS's Wayland it redraws all of
	     * it at every change; the radial one took 150 ms per frame on a fast core (the TV: seconds per focus move with the
	     * pointer, frames queued up), the linear one 10 ms */
	    "window{background-image:linear-gradient(#172130, #0b0f14 70%);color:#e8eaf0;}"
	    ".brand{font-size:76px;font-weight:800;}.sub{font-size:34px;color:#3ddc84;}"
	    /* the version as a chip next to the name, in the green of the subtitle */
	    ".ver{font-size:26px;font-weight:700;color:#3ddc84;background:rgba(61,220,132,0.12);"
	    "border:1px solid rgba(61,220,132,0.35);border-radius:999px;padding:4px 18px;}"
	    ".card{background:rgba(255,255,255,0.05);border:1px solid rgba(255,255,255,0.08);border-radius:32px;padding:36px 44px;}"
	    ".k{font-size:30px;color:#b4bdcc;}.url{font-size:68px;font-weight:800;color:#ffffff;}"
	    ".pink{font-size:32px;font-weight:bold;color:#c9d1dc;letter-spacing:4px;}"
	    ".pin{font-size:84px;font-weight:800;color:#3ddc84;letter-spacing:8px;}"
	    ".hint{font-size:26px;color:#93a0b4;}.status{font-size:28px;color:#9fe8c2;}"
	    ".h{font-size:38px;font-weight:bold;}.count{font-size:28px;font-weight:bold;color:#05200f;background:#3ddc84;border-radius:18px;padding:2px 16px;}"
	    ".tile{padding:18px;border-radius:28px;background:rgba(255,255,255,0.05);}.tilet{font-size:26px;}"
	    /* the focused tile (remote) and the one under the pointer */
	    "flowboxchild{outline:none;border-radius:32px;padding:6px;}"
	    "flowboxchild:focus .tile,flowboxchild:focus-visible .tile{background:rgba(255,255,255,0.16);box-shadow:0 0 0 4px #ffffff;}"
	    "flowboxchild:hover .tile{background:rgba(255,255,255,0.16);}"
	    ".empty{font-size:30px;color:#93a0b4;}"
	    /* the status lights (top right): small pills of one size */
	    ".pill{min-height:46px;padding:0 16px 0 12px;border-radius:23px;background:#1a2128;border:1px solid #2a333d;}"
	    ".pill.bad{background:#2a1719;border-color:#5a2a2e;}.pill.warn{background:#2a2416;border-color:#5a4a26;}"
	    ".pillt{font-size:22px;color:#e8edf2;}.pill.none .pillt{color:#9aa6b2;}"
	    ".sline{font-size:21px;color:#9aa6b2;}"
	    "button.again{font-size:22px;font-weight:600;padding:8px 22px;border-radius:999px;border:1px solid #3a4550;"
	    "background:#1a2128;color:#e8edf2;box-shadow:none;outline:none;}"
	    "button.again:focus-visible,button.again:focus{box-shadow:0 0 0 4px #ffffff;}button.again:hover{background:#24303a;}");
	gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(css),
	                                           GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	GtkWidget *w = gtk_application_window_new(app);
	gtk_window_set_title(GTK_WINDOW(w), "ATL WebOS");
	gtk_window_set_decorated(GTK_WINDOW(w), FALSE);
	gtk_window_set_default_size(GTK_WINDOW(w), 1920, 1080);

	GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 34);
	gtk_widget_set_margin_start(root, 90);
	gtk_widget_set_margin_end(root, 90);
	gtk_widget_set_margin_top(root, 64);
	gtk_widget_set_margin_bottom(root, 50);

	/* header */
	GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 24);
	char *logo = g_build_filename(dir, "bin", "logo.png", NULL);
	gtk_box_append(GTK_BOX(hdr), picture(logo, 160)); /* as tall as the status block on the right */
	g_free(logo);
	GtkWidget *ht = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_valign(ht, GTK_ALIGN_CENTER);
	GtkWidget *tl = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 18);
	gtk_box_append(GTK_BOX(tl), label("ATL WebOS", "brand"));
	char *ver = appinfo_str(dir, "version");
	if (ver) {
		char *vt = g_strconcat("v", ver, NULL);
		GtkWidget *vl = label(vt, "ver");
		g_free(vt);
		gtk_widget_set_valign(vl, GTK_ALIGN_CENTER);
		gtk_widget_set_margin_start(vl, 6);
		gtk_box_append(GTK_BOX(tl), vl);
		g_free(ver);
	}
	gtk_box_append(GTK_BOX(ht), tl);
	gtk_box_append(GTK_BOX(ht), label("Android apps on your TV \u00b7 no root", "sub"));
	gtk_box_append(GTK_BOX(hdr), ht);
	GtkWidget *sp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_widget_set_hexpand(sp, TRUE);
	gtk_box_append(GTK_BOX(hdr), sp);
	gtk_box_append(GTK_BOX(hdr), status_block());
	gtk_box_append(GTK_BOX(root), hdr);

	/* connect card: QR code | address | PIN */
	GtkWidget *card = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 40);
	gtk_widget_add_css_class(card, "card");
	qr_p = gtk_picture_new();
	gtk_picture_set_can_shrink(GTK_PICTURE(qr_p), FALSE); /* its own size: sharp modules */
	gtk_widget_set_valign(qr_p, GTK_ALIGN_CENTER);
	gtk_widget_set_visible(qr_p, FALSE);
	gtk_box_append(GTK_BOX(card), qr_p);
	GtkWidget *c1 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
	gtk_widget_set_valign(c1, GTK_ALIGN_CENTER);
	gtk_widget_set_hexpand(c1, TRUE);
	GtkWidget *kl = label("Scan the code, or open this address on your phone or PC (same Wi-Fi):", "k");
	gtk_label_set_wrap(GTK_LABEL(kl), TRUE);
	gtk_box_append(GTK_BOX(c1), kl);
	url_l = label("", "url");
	gtk_box_append(GTK_BOX(c1), url_l);
	GtkWidget *hl = label("Keep this screen open while you use the page. Back or Exit closes it.", "hint");
	gtk_label_set_wrap(GTK_LABEL(hl), TRUE);
	gtk_box_append(GTK_BOX(c1), hl);
	GtkWidget *c2 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_widget_set_valign(c2, GTK_ALIGN_CENTER);
	gtk_box_append(GTK_BOX(c2), label("PIN", "pink"));
	pin_l = label("", "pin");
	gtk_box_append(GTK_BOX(c2), pin_l);
	gtk_box_append(GTK_BOX(card), c1);
	gtk_box_append(GTK_BOX(card), c2);
	gtk_box_append(GTK_BOX(root), card);

	status_l = label("", "status");
	gtk_label_set_ellipsize(GTK_LABEL(status_l), PANGO_ELLIPSIZE_END);
	gtk_box_append(GTK_BOX(root), status_l);

	/* apps */
	GtkWidget *ah = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
	gtk_box_append(GTK_BOX(ah), label("Your Android apps", "h"));
	count_l = label("0", "count");
	gtk_widget_set_valign(count_l, GTK_ALIGN_CENTER);
	gtk_box_append(GTK_BOX(ah), count_l);
	gtk_box_append(GTK_BOX(root), ah);
	empty_l = label("No apps yet. Add one from your phone; it appears here and on the home screen.", "empty");
	gtk_box_append(GTK_BOX(root), empty_l);
	grid = gtk_flow_box_new();
	gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(grid), GTK_SELECTION_NONE);
	gtk_flow_box_set_activate_on_single_click(GTK_FLOW_BOX(grid), TRUE);
	g_signal_connect(grid, "child-activated", G_CALLBACK(on_tile), NULL);
	GtkEventController *gm = gtk_event_controller_motion_new();
	g_signal_connect(gm, "motion", G_CALLBACK(on_grid_motion), NULL);
	gtk_widget_add_controller(grid, gm);
	g_signal_connect(grid, "keynav-failed", G_CALLBACK(on_grid_keynav_failed), NULL);
	gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(grid), 8);
	gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(grid), 28);
	gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(grid), 28);
	gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(grid), TRUE);
	gtk_widget_set_valign(grid, GTK_ALIGN_START);
	GtkWidget *sc = gtk_scrolled_window_new(); /* many apps: the rows below the screen edge are cut off cleanly */
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_EXTERNAL);
	gtk_widget_set_vexpand(sc, TRUE);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), grid);
	gtk_box_append(GTK_BOX(root), sc);

	gtk_window_set_child(GTK_WINDOW(w), root);
	GtkEventController *keys = gtk_event_controller_key_new();
	g_signal_connect(keys, "key-pressed", G_CALLBACK(on_key), app);
	/* first, before the tiles take the arrows: every key is logged and puts the keys in the lead */
	gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
	gtk_widget_add_controller(w, keys);
	GtkEventController *wm = gtk_event_controller_motion_new();
	gtk_event_controller_set_propagation_phase(wm, GTK_PHASE_CAPTURE);
	g_signal_connect(wm, "motion", G_CALLBACK(on_win_motion), NULL);
	gtk_widget_add_controller(w, wm);
	refresh(NULL);
	GtkFlowBoxChild *first = gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(grid), 0);
	if (first) /* the remote starts on the apps, not on "Check again" (first in the focus order) */
		focus_tile(first);
	g_timeout_add_seconds(2, refresh, NULL);
	gtk_window_fullscreen(GTK_WINDOW(w));
	gtk_window_present(GTK_WINDOW(w));
}

int main(int argc, char **argv)
{
	if (argc < 2)
		return 2;
	dir = argv[1];
	GtkApplication *app = gtk_application_new("io.github.sarahahzub.webosatl", G_APPLICATION_NON_UNIQUE);
	the_app = G_APPLICATION(app);
	g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
	char *args[] = {argv[0], NULL};
	return g_application_run(G_APPLICATION(app), 1, args);
}
