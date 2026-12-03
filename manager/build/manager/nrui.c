/* nrui: the TV window of ATL WebOS (no root). Shows the address (and its QR code, run/qr.png) and PIN of the manager's
 * web page (nrmgr.py), its latest status line and the installed Android apps with their icons; refreshes every 2 s. Runs on the ATL runtime's
 * GTK 4 (rt/AppRun with ATL_EXEC). Usage: nrui <manager app folder> */
#include <gtk/gtk.h>
#include <string.h>

static const char *dir;
static GtkWidget *url_l, *pin_l, *status_l, *grid, *empty_l, *count_l, *qr_p;
static char *last_apps, *last_url;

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
		while ((c = gtk_widget_get_first_child(grid)))
			gtk_flow_box_remove(GTK_FLOW_BOX(grid), c);
		for (guint i = 0; i < ids->len; i++) {
			const char *id = strchr(g_ptr_array_index(ids, i), '\t') + 1;
			char *ad = g_build_filename(apps, id, NULL), *icon = g_build_filename(ad, "icon.png", NULL);
			char *title = app_title(ad, id);
			GtkWidget *tile = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
			gtk_widget_add_css_class(tile, "tile");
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
		gtk_widget_set_visible(empty_l, ids->len == 0);
		char *cnt = g_strdup_printf("%u", ids->len);
		gtk_label_set_text(GTK_LABEL(count_l), cnt);
		g_free(cnt);
	}
	g_string_free(key, TRUE);
	g_ptr_array_unref(ids);
	g_free(apps);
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
	gtk_label_set_text(GTK_LABEL(status_l), last ? last + 1 : (st ? st : ""));
	rebuild_grid();
	g_free(u);
	g_free(p);
	g_free(st);
	return G_SOURCE_CONTINUE;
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
	    "window{background-image:radial-gradient(circle at 50% 0%, #1d2836, #0b0f14 70%);color:#e8eaf0;}"
	    ".brand{font-size:64px;font-weight:800;}.sub{font-size:30px;color:#3ddc84;}"
	    ".ver{font-size:28px;color:#93a0b4;}"
	    ".card{background:rgba(255,255,255,0.05);border:1px solid rgba(255,255,255,0.08);border-radius:32px;padding:36px 44px;}"
	    ".k{font-size:30px;color:#b4bdcc;}.url{font-size:68px;font-weight:800;color:#ffffff;}"
	    ".pink{font-size:32px;font-weight:bold;color:#c9d1dc;letter-spacing:4px;}"
	    ".pin{font-size:84px;font-weight:800;color:#3ddc84;letter-spacing:8px;}"
	    ".hint{font-size:26px;color:#93a0b4;}.status{font-size:28px;color:#9fe8c2;}"
	    ".h{font-size:38px;font-weight:bold;}.count{font-size:28px;font-weight:bold;color:#05200f;background:#3ddc84;border-radius:18px;padding:2px 16px;}"
	    ".tile{padding:18px;border-radius:28px;background:rgba(255,255,255,0.05);}.tilet{font-size:26px;}"
	    ".empty{font-size:30px;color:#93a0b4;}");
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
	gtk_box_append(GTK_BOX(hdr), picture(logo, 128));
	g_free(logo);
	GtkWidget *ht = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_widget_set_valign(ht, GTK_ALIGN_CENTER);
	GtkWidget *tl = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 18);
	gtk_box_append(GTK_BOX(tl), label("ATL WebOS", "brand"));
	char *ver = appinfo_str(dir, "version");
	if (ver) {
		GtkWidget *vl = label(ver, "ver");
		gtk_widget_set_valign(vl, GTK_ALIGN_CENTER);
		gtk_widget_set_margin_start(vl, 6);
		gtk_box_append(GTK_BOX(tl), vl);
		g_free(ver);
	}
	gtk_box_append(GTK_BOX(ht), tl);
	gtk_box_append(GTK_BOX(ht), label("Android apps on your TV \u00b7 no root", "sub"));
	gtk_box_append(GTK_BOX(hdr), ht);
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
	gtk_widget_add_controller(w, keys);
	refresh(NULL);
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
	g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
	char *args[] = {argv[0], NULL};
	return g_application_run(G_APPLICATION(app), 1, args);
}
