/* svgloader.c: gdk-pixbuf's SVG module, for the two users the runtime has: GTK's own icons, and the pictures the manager
 * writes for Android vector and adaptive icons (apkinfo.py). nanosvg reads the shapes. It draws a plain picture itself;
 * one with clip paths, group opacity or embedded pictures is drawn with cairo. No text, filters or masks. */
#define GDK_PIXBUF_ENABLE_BACKEND
#include <cairo.h>
#include <gdk-pixbuf/gdk-pixbuf-io.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#define NANOSVG_IMPLEMENTATION
#define NANOSVGRAST_IMPLEMENTATION
#include <nanosvg.h>
#include <nanosvgrast.h>

#define MAX_SIDE 4096
#define EXPORT __attribute__((visibility("default")))

struct load {
	GdkPixbufModuleSizeFunc size;
	GdkPixbufModulePreparedFunc prepared;
	GdkPixbufModuleUpdatedFunc updated;
	gpointer user;
	GString *data;
};

struct element {
	gboolean pushed; /* drawn into a cairo group, painted with alpha at its end */
	gboolean clip;   /* a clipPath or a shape in one */
	gboolean hidden;
	double alpha;
	char *id;
};

struct drawing {
	cairo_t *cr;
	GArray *open;      /* struct element: the elements around the current one */
	GHashTable *clips; /* id -> cairo_path_t */
	double w, h;
	gboolean sized;
	double vx, vy, vw, vh; /* viewBox */
};

/* ---- pictures with groups ---- */

static const char *attr(const char **names, const char **values, const char *name)
{
	for (; *names; names++, values++)
		if (!strcmp(*names, name))
			return *values;
	return NULL;
}

static double number(const char *s, double otherwise)
{
	return s ? g_ascii_strtod(s, NULL) : otherwise;
}

static void clip_all(cairo_t *cr)
{
	cairo_new_path(cr);
	cairo_clip(cr);
}

static void transform(cairo_t *cr, const char *s)
{
	while (s && *s) {
		char name[16] = "";
		double a[6] = {0};
		int n = 0, len = 0;
		while (*s == ' ' || *s == ',')
			s++;
		while (*s && *s != '(' && len < 15)
			name[len++] = *s++;
		if (*s != '(')
			return;
		s++;
		while (*s && *s != ')') {
			char *end;
			double x = g_ascii_strtod(s, &end);
			if (end == s) {
				s++;
				continue;
			}
			if (n < 6)
				a[n++] = x;
			s = end;
		}
		if (*s)
			s++;
		if (!strcmp(name, "translate")) {
			cairo_translate(cr, a[0], a[1]);
		} else if (!strcmp(name, "scale")) {
			double y = n > 1 ? a[1] : a[0];
			if (a[0] && y)
				cairo_scale(cr, a[0], y);
			else
				clip_all(cr);
		} else if (!strcmp(name, "rotate")) {
			cairo_translate(cr, a[1], a[2]);
			cairo_rotate(cr, a[0] * G_PI / 180);
			cairo_translate(cr, -a[1], -a[2]);
		} else if (!strcmp(name, "matrix")) {
			cairo_matrix_t m;
			cairo_matrix_init(&m, a[0], a[1], a[2], a[3], a[4], a[5]);
			if (a[0] * a[3] - a[1] * a[2])
				cairo_transform(cr, &m);
			else
				clip_all(cr);
		}
	}
}

static void add_path(cairo_t *cr, const NSVGshape *shape)
{
	for (const NSVGpath *p = shape->paths; p; p = p->next) {
		cairo_move_to(cr, p->pts[0], p->pts[1]);
		for (int i = 0; i < p->npts - 1; i += 3) {
			const float *c = p->pts + i * 2;
			cairo_curve_to(cr, c[2], c[3], c[4], c[5], c[6], c[7]);
		}
		if (p->closed)
			cairo_close_path(cr);
	}
}

/* one element, read by nanosvg as a picture of its own; its transform is cairo's */
static NSVGimage *read_shape(const char *element, const char **names, const char **values, gboolean clip)
{
	GString *s = g_string_new("<svg width=\"100\" height=\"100\" viewBox=\"0 0 100 100\"><");
	g_string_append(s, element);
	for (; *names; names++, values++) {
		if (!strcmp(*names, "clip-path") || !strcmp(*names, "transform"))
			continue;
		char *value = g_markup_escape_text(*values, -1);
		g_string_append_printf(s, " %s=\"%s\"", *names, value);
		g_free(value);
	}
	g_string_append(s, clip ? " fill=\"#000\"/></svg>" : "/></svg>");
	NSVGimage *image = nsvgParse(s->str, "px", 96);
	g_string_free(s, TRUE);
	return image;
}

static void set_colour(cairo_t *cr, unsigned c)
{
	cairo_set_source_rgba(cr, (c & 255) / 255.0, (c >> 8 & 255) / 255.0, (c >> 16 & 255) / 255.0, (c >> 24) / 255.0);
}

static void draw_shape(cairo_t *cr, const char *element, const char **names, const char **values)
{
	NSVGimage *image = read_shape(element, names, values, FALSE);
	for (NSVGshape *s = image ? image->shapes : NULL; s; s = s->next) {
		cairo_new_path(cr);
		add_path(cr, s);
		if (s->fill.type == NSVG_PAINT_COLOR) {
			set_colour(cr, s->fill.color);
			cairo_set_fill_rule(cr, s->fillRule ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING);
			cairo_fill_preserve(cr);
		}
		if (s->stroke.type == NSVG_PAINT_COLOR && s->strokeWidth > 0) {
			set_colour(cr, s->stroke.color);
			cairo_set_line_width(cr, s->strokeWidth);
			cairo_set_miter_limit(cr, 4);
			cairo_stroke_preserve(cr);
		}
		cairo_new_path(cr);
	}
	if (image)
		nsvgDelete(image);
}

/* an embedded picture (data: URL), centred in its box */
static void draw_picture(cairo_t *cr, const char *href, double x, double y, double w, double h)
{
	const char *base64 = href ? strstr(href, ";base64,") : NULL;
	gsize len;
	if (!base64)
		return;
	guchar *data = g_base64_decode(base64 + 8, &len);
	if (len < 4 || (memcmp(data, "\x89PNG", 4) && memcmp(data, "\xff\xd8\xff", 3))) { /* no SVG in an SVG in an SVG */
		g_free(data);
		return;
	}
	GInputStream *in = g_memory_input_stream_new_from_data(data, len, g_free);
	GdkPixbuf *p = gdk_pixbuf_new_from_stream(in, NULL, NULL);
	g_object_unref(in);
	if (!p)
		return;
	int pw = gdk_pixbuf_get_width(p), ph = gdk_pixbuf_get_height(p);
	int from = gdk_pixbuf_get_rowstride(p), channels = gdk_pixbuf_get_n_channels(p);
	const guchar *src = gdk_pixbuf_read_pixels(p);
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
	guchar *dst = cairo_image_surface_get_data(s);
	int to = cairo_image_surface_get_stride(s);
	for (int j = 0; dst && j < ph; j++) {
		guint32 *o = (guint32 *)(dst + j * to);
		for (int i = 0; i < pw; i++) {
			const guchar *q = src + j * from + i * channels;
			unsigned a = channels == 4 ? q[3] : 255;
			o[i] = a << 24 | (q[0] * a + 127) / 255 << 16 | (q[1] * a + 127) / 255 << 8 | (q[2] * a + 127) / 255;
		}
	}
	cairo_surface_mark_dirty(s);
	cairo_save(cr);
	double k = MIN(w / pw, h / ph);
	if (k > 0) {
		cairo_translate(cr, x + (w - pw * k) / 2, y + (h - ph * k) / 2);
		cairo_scale(cr, k, k);
		cairo_set_source_surface(cr, s, 0, 0);
		cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
		cairo_rectangle(cr, 0, 0, pw, ph);
		cairo_fill(cr);
	}
	cairo_restore(cr);
	cairo_surface_destroy(s);
	g_object_unref(p);
}

static void use_clip(struct drawing *d, const char *reference)
{
	if (!reference || !g_str_has_prefix(reference, "url(#"))
		return;
	char *id = g_strndup(reference + 5, strcspn(reference + 5, ")"));
	const cairo_path_t *path = g_hash_table_lookup(d->clips, id);
	g_free(id);
	if (!path)
		return;
	cairo_new_path(d->cr);
	cairo_append_path(d->cr, path);
	cairo_clip(d->cr);
}

static void element_start(GMarkupParseContext *context, const char *name, const char **names, const char **values, gpointer user,
                          GError **error)
{
	static const char *const not_drawn[] = {"defs", "mask", "filter", "pattern", "symbol", "marker", "metadata", NULL};
	struct drawing *d = user;
	cairo_t *cr = d->cr;
	struct element e = {.alpha = 1};
	const struct element *around = d->open->len ? &g_array_index(d->open, struct element, d->open->len - 1) : &e;
	gboolean in_clip = around->clip, in_hidden = around->hidden;
	cairo_save(cr);
	if (!strcmp(name, "svg") && !d->sized) {
		double k = MIN(d->w / d->vw, d->h / d->vh);
		d->sized = TRUE;
		cairo_translate(cr, (d->w - d->vw * k) / 2, (d->h - d->vh * k) / 2);
		cairo_scale(cr, k, k);
		cairo_translate(cr, -d->vx, -d->vy);
	} else if (!strcmp(name, "clipPath")) {
		e.clip = TRUE;
		e.id = g_strdup(attr(names, values, "id"));
		cairo_new_path(cr);
	} else if (in_clip) {
		e.clip = TRUE;
		transform(cr, attr(names, values, "transform"));
		NSVGimage *image = read_shape(name, names, values, TRUE);
		for (NSVGshape *s = image ? image->shapes : NULL; s; s = s->next)
			add_path(cr, s);
		if (image)
			nsvgDelete(image);
	} else if (in_hidden || g_strv_contains(not_drawn, name)) {
		e.hidden = TRUE;
	} else {
		transform(cr, attr(names, values, "transform"));
		use_clip(d, attr(names, values, "clip-path"));
		if (!strcmp(name, "g")) {
			e.alpha = CLAMP(number(attr(names, values, "opacity"), 1), 0, 1);
			if (e.alpha < 1) {
				e.pushed = TRUE;
				cairo_push_group(cr);
			}
		} else if (!strcmp(name, "image")) {
			draw_picture(cr, attr(names, values, "href"), number(attr(names, values, "x"), 0), number(attr(names, values, "y"), 0),
			             number(attr(names, values, "width"), 0), number(attr(names, values, "height"), 0));
		} else {
			draw_shape(cr, name, names, values);
		}
	}
	g_array_append_val(d->open, e);
}

static void element_end(GMarkupParseContext *context, const char *name, gpointer user, GError **error)
{
	struct drawing *d = user;
	struct element e = g_array_index(d->open, struct element, d->open->len - 1);
	g_array_set_size(d->open, d->open->len - 1);
	if (e.pushed) {
		cairo_pop_group_to_source(d->cr);
		cairo_paint_with_alpha(d->cr, e.alpha);
	}
	cairo_restore(d->cr);
	if (!strcmp(name, "clipPath")) { /* in the coordinates of the place it stands in */
		if (e.id)
			g_hash_table_insert(d->clips, e.id, cairo_copy_path(d->cr));
		cairo_new_path(d->cr);
	}
}

static void read_size(GMarkupParseContext *context, const char *name, const char **names, const char **values, gpointer user, GError **error)
{
	struct drawing *d = user;
	if (strcmp(name, "svg") || d->sized)
		return;
	d->sized = TRUE;
	const char *box = attr(names, values, "viewBox");
	if (box) {
		double x[4] = {0};
		for (int i = 0; i < 4 && *box;) {
			char *end;
			double v = g_ascii_strtod(box, &end);
			if (end == box) {
				box++;
				continue;
			}
			x[i++] = v;
			box = end;
		}
		d->vx = x[0];
		d->vy = x[1];
		d->vw = x[2];
		d->vh = x[3];
	}
	d->w = number(attr(names, values, "width"), d->vw);
	d->h = number(attr(names, values, "height"), d->vh);
	if (!(d->vw > 0 && d->vh > 0)) {
		d->vw = d->w;
		d->vh = d->h;
	}
}

static gboolean walk(const GMarkupParser *parser, const GString *data, struct drawing *d)
{
	GMarkupParseContext *context = g_markup_parse_context_new(parser, 0, d, NULL);
	gboolean ok = g_markup_parse_context_parse(context, data->str, data->len, NULL) && g_markup_parse_context_end_parse(context, NULL);
	g_markup_parse_context_free(context);
	return ok;
}

static gboolean ask_size(const struct load *l, double width, double height, int *w, int *h)
{
	if (!(width > 0 && height > 0 && width <= 65536 && height <= 65536))
		return FALSE;
	*w = MAX((int)lrint(width), 1);
	*h = MAX((int)lrint(height), 1);
	if (l->size)
		l->size(w, h, l->user);
	return *w > 0 && *h > 0 && *w <= MAX_SIDE && *h <= MAX_SIDE;
}

static GdkPixbuf *draw_groups(const struct load *l)
{
	static const GMarkupParser size = {.start_element = read_size}, draw = {.start_element = element_start, .end_element = element_end};
	struct drawing d = {0};
	int w, h;
	if (!walk(&size, l->data, &d) || !(d.vw > 0 && d.vh > 0) || !ask_size(l, d.w, d.h, &w, &h))
		return NULL;
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
	d.cr = cairo_create(s);
	d.w = w;
	d.h = h;
	d.sized = FALSE;
	d.open = g_array_new(FALSE, FALSE, sizeof(struct element));
	d.clips = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)cairo_path_destroy);
	gboolean ok = walk(&draw, l->data, &d) && cairo_status(d.cr) == CAIRO_STATUS_SUCCESS;
	for (guint i = 0; i < d.open->len; i++) /* broken off in the middle */
		g_free(g_array_index(d.open, struct element, i).id);
	g_array_free(d.open, TRUE);
	g_hash_table_destroy(d.clips);
	cairo_destroy(d.cr);
	cairo_surface_flush(s);
	GdkPixbuf *p = ok ? gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, w, h) : NULL;
	for (int y = 0; p && y < h; y++) {
		const guint32 *in = (const guint32 *)(cairo_image_surface_get_data(s) + y * cairo_image_surface_get_stride(s));
		guchar *out = gdk_pixbuf_get_pixels(p) + y * gdk_pixbuf_get_rowstride(p);
		for (int x = 0; x < w; x++, out += 4) {
			unsigned a = in[x] >> 24;
			for (int c = 0; c < 3; c++)
				out[c] = a ? MIN(((in[x] >> (16 - 8 * c) & 255) * 255 + a / 2) / a, 255) : 0;
			out[3] = a;
		}
	}
	cairo_surface_destroy(s);
	return p;
}

/* ---- plain pictures ---- */

/* nanosvg's time for a line goes with its width and the number of its dashes, also outside the picture */
static void limit_strokes(NSVGimage *image, float scale)
{
	for (NSVGshape *s = image->shapes; s; s = s->next) {
		float dashes = 0;
		s->strokeWidth = MIN(s->strokeWidth, 4 * MAX_SIDE / scale);
		for (int i = 0; i < s->strokeDashCount; i++)
			dashes += s->strokeDashArray[i];
		if (dashes * scale < 0.1f)
			s->strokeDashCount = 0;
	}
}

static GdkPixbuf *draw_plain(const struct load *l)
{
	static const GMarkupParser any;
	if (!walk(&any, l->data, NULL))
		return NULL;
	NSVGimage *image = nsvgParse(l->data->str, "px", 96); /* writes into the text */
	GdkPixbuf *p = NULL;
	int w, h;
	if (image && ask_size(l, image->width, image->height, &w, &h)) {
		float scale = MIN(w / image->width, h / image->height);
		limit_strokes(image, scale);
		NSVGrasterizer *r = nsvgCreateRasterizer();
		p = r ? gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, w, h) : NULL;
		if (p)
			nsvgRasterize(r, image, 0, 0, scale, gdk_pixbuf_get_pixels(p), w, h, gdk_pixbuf_get_rowstride(p));
		if (r)
			nsvgDeleteRasterizer(r);
	}
	if (image)
		nsvgDelete(image);
	return p;
}

/* ---- gdk-pixbuf's module functions ---- */

static gpointer load_begin(GdkPixbufModuleSizeFunc size, GdkPixbufModulePreparedFunc prepared, GdkPixbufModuleUpdatedFunc updated,
                           gpointer user, GError **error)
{
	struct load *l = g_new0(struct load, 1);
	l->size = size;
	l->prepared = prepared;
	l->updated = updated;
	l->user = user;
	l->data = g_string_new(NULL);
	return l;
}

static gboolean load_more(gpointer context, const guchar *data, guint size, GError **error)
{
	struct load *l = context;
	g_string_append_len(l->data, (const char *)data, size);
	return TRUE;
}

static gboolean load_stop(gpointer context, GError **error)
{
	struct load *l = context;
	const char *text = l->data->str;
	gboolean groups = strstr(text, "<image") || strstr(text, " clip-path=\"url(") || strstr(text, "<g opacity=");
	GdkPixbuf *p = groups ? draw_groups(l) : draw_plain(l);
	if (p) {
		if (l->prepared)
			l->prepared(p, NULL, l->user);
		if (l->updated)
			l->updated(p, 0, 0, gdk_pixbuf_get_width(p), gdk_pixbuf_get_height(p), l->user);
		g_object_unref(p);
	} else {
		g_set_error_literal(error, GDK_PIXBUF_ERROR, GDK_PIXBUF_ERROR_CORRUPT_IMAGE, "cannot read this SVG");
	}
	g_string_free(l->data, TRUE);
	g_free(l);
	return p != NULL;
}

EXPORT void fill_vtable(GdkPixbufModule *module)
{
	module->begin_load = load_begin;
	module->load_increment = load_more;
	module->stop_load = load_stop;
}

/* as librsvg's module, whose entry in loaders.cache stays */
EXPORT void fill_info(GdkPixbufFormat *info)
{
	static GdkPixbufModulePattern signature[] = {{" <svg", "*    ", 100}, {" <!DOCTYPE svg", "*             ", 100}, {NULL, NULL, 0}};
	static char *mime_types[] = {"image/svg+xml", "image/svg", "image/svg-xml", "image/vnd.adobe.svg+xml", "text/xml-svg",
	                             "image/svg+xml-compressed", NULL};
	static char *extensions[] = {"svg", "svgz", "svg.gz", NULL};
	info->name = "svg";
	info->signature = signature;
	info->description = "Scalable Vector Graphics";
	info->mime_types = mime_types;
	info->extensions = extensions;
	info->flags = GDK_PIXBUF_FORMAT_SCALABLE | GDK_PIXBUF_FORMAT_THREADSAFE;
	info->license = "LGPL";
}
