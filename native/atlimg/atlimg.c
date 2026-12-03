/* atlimg: render an app icon file (PNG, WebP, SVG) to a square RGBA PNG. Runs with the ATL runtime's libraries:
 *   /tmp/atl32/atl/sys/lib/ld-linux.so.3 --library-path /tmp/atl32/atl/sys/lib atlimg <in> <out.png> <size>
 * WebP is decoded with libwebp (the runtime has no gdk-pixbuf WebP loader); everything else goes through gdk-pixbuf
 * (its built-in PNG support and the runtime's librsvg loader, GDK_PIXBUF_MODULE_FILE). The image is scaled to fit
 * <size> x <size>, centred on a transparent square. Exit 0 = written. */
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <webp/decode.h>

static void free_px(guchar *px, gpointer data) { (void)data; WebPFree(px); }

int main(int argc, char **argv)
{
	if (argc < 4) {
		fprintf(stderr, "usage: atlimg <in> <out.png> <size>\n");
		return 2;
	}
	int size = atoi(argv[3]);
	if (size < 16 || size > 1024)
		size = 192;
	gchar *buf = NULL;
	gsize len = 0;
	GError *err = NULL;
	if (!g_file_get_contents(argv[1], &buf, &len, &err)) {
		fprintf(stderr, "atlimg: %s\n", err->message);
		return 1;
	}
	GdkPixbuf *src = NULL;
	if (len > 12 && !memcmp(buf, "RIFF", 4) && !memcmp(buf + 8, "WEBP", 4)) {
		int w = 0, h = 0;
		uint8_t *px = WebPDecodeRGBA((const uint8_t *)buf, len, &w, &h);
		if (!px) {
			fprintf(stderr, "atlimg: WebP decode failed\n");
			return 1;
		}
		src = gdk_pixbuf_new_from_data(px, GDK_COLORSPACE_RGB, TRUE, 8, w, h, w * 4, free_px, NULL);
	} else {
		/* SVG at the target size (crisp), bitmaps at their own size */
		src = gdk_pixbuf_new_from_file_at_scale(argv[1], size, size, TRUE, &err);
		if (!src) {
			fprintf(stderr, "atlimg: %s\n", err ? err->message : "load failed");
			return 1;
		}
	}
	g_free(buf);
	int w = gdk_pixbuf_get_width(src), h = gdk_pixbuf_get_height(src);
	double s = (double)size / (w > h ? w : h);
	int nw = (int)(w * s + 0.5), nh = (int)(h * s + 0.5);
	if (nw < 1) nw = 1;
	if (nh < 1) nh = 1;
	GdkPixbuf *out = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, size, size);
	gdk_pixbuf_fill(out, 0x00000000);
	GdkPixbuf *rgba = gdk_pixbuf_get_has_alpha(src) ? g_object_ref(src) : gdk_pixbuf_add_alpha(src, FALSE, 0, 0, 0);
	gdk_pixbuf_composite(rgba, out, (size - nw) / 2, (size - nh) / 2, nw, nh, (size - nw) / 2.0, (size - nh) / 2.0,
	                     s, s, GDK_INTERP_HYPER, 255);
	if (!gdk_pixbuf_save(out, argv[2], "png", &err, NULL)) {
		fprintf(stderr, "atlimg: save: %s\n", err->message);
		return 1;
	}
	printf("%dx%d -> %d\n", w, h, size);
	return 0;
}
