/* ====================================================================================================================
 * 4. whole-window drawing (ATL_SKIA_ROOT, on by default with ATL_SKIA=1; ATL_SKIA_ROOT=0 turns it off)
 *
 * Android draws a window into one buffer: every view, its background, its text and its children go through one Skia
 * canvas, once per frame. ATL's views are GTK widgets, and before this each view that drew through Skia gave GTK a
 * texture of its own (a Compose screen some 30 per frame), which GTK then composited: on the TV's GPU that was well
 * over 100 MB of textures for one screen of a Compose app.
 *
 * Here the outermost view of a window (WrapperWidget.c calls atlskia_root_begin/render/end around its snapshot) has
 * its whole widget tree snapshotted as usual, and the GSK render nodes GTK made are drawn by Skia into one surface,
 * which goes to GTK as one texture:
 *   - views that draw through SkiaCanvas record a drawable instead of drawing pixels (Ctx::pic): GTK gets a 1x1
 *     placeholder texture that carries the picture, and the picture is played back here at its place in the tree;
 *   - what GTK draws itself (labels, images, buttons, CSS backgrounds and borders, shadows) is drawn from its render
 *     nodes: colors, gradients, borders, textures, Pango glyphs (the same font file and glyph ids Pango chose), paths,
 *     clips, transforms, opacity, blend, masks, blur, shadows;
 *   - a video hole (a composite node that clears) is cleared here too, and appended to GTK's own snapshot before the
 *     texture, so the TV's video plane still shows through.
 * On the GPU the surface is one of up to three GL textures of the window's size, reused once GTK gives one back: some
 * 8 MB each at 1080p, whatever the number of views.
 * The surface still has the last frame, so only the areas where the window's nodes changed are drawn again (Damage).
 * ==================================================================================================================== */

enum {
	N_CONTAINER = 1, N_CAIRO, N_COLOR, N_LINEAR, N_REP_LINEAR, N_RADIAL, N_REP_RADIAL, N_CONIC, N_BORDER, N_TEXTURE,
	N_INSET, N_OUTSET, N_TRANSFORM, N_OPACITY, N_COLOR_MATRIX, N_REPEAT, N_CLIP, N_ROUNDED_CLIP, N_SHADOW, N_BLEND,
	N_CROSS_FADE, N_TEXT, N_BLUR, N_DEBUG, N_GL_SHADER, N_TEXTURE_SCALE, N_MASK, N_FILL, N_STROKE, N_SUBSURFACE,
	N_COMPOSITE /* ATL's backport, appended after GSK_SUBSURFACE_NODE */
};

struct GRGBA { float r, g, b, a; };
struct GSize { float w, h; };
struct GRRect { GRect bounds; GSize corner[4]; };
struct GStop { float offset; GRGBA color; };
struct GShadow { GRGBA color; float dx, dy, radius; };
struct PGlyph { uint32_t glyph; int32_t width, x_offset, y_offset; uint32_t attr; }; /* PangoGlyphInfo */

typedef void *P;
struct Gsk {
	int state = 0; /* 0 not loaded, 1 ok, -1 missing functions */
	int (*type)(P);
	void (*bounds)(P, GRect *);
	unsigned (*cont_n)(P);
	P (*cont_child)(P, unsigned);
	P (*cairo_surface)(P);
	const GRGBA *(*color)(P);
	const GPoint *(*lin_start)(P);
	const GPoint *(*lin_end)(P);
	const GStop *(*lin_stops)(P, gsize *);
	const GPoint *(*rad_center)(P);
	float (*rad_h)(P), (*rad_v)(P), (*rad_start)(P), (*rad_end)(P);
	const GStop *(*rad_stops)(P, gsize *);
	const GPoint *(*con_center)(P);
	float (*con_rotation)(P);
	const GStop *(*con_stops)(P, gsize *);
	const GRRect *(*border_outline)(P);
	const float *(*border_widths)(P);
	const GRGBA *(*border_colors)(P);
	P (*tex)(P);
	P (*texs_tex)(P);
	int (*texs_filter)(P);
	const GRRect *(*in_outline)(P), *(*out_outline)(P);
	const GRGBA *(*in_color)(P), *(*out_color)(P);
	float (*in_dx)(P), (*in_dy)(P), (*in_spread)(P), (*in_blur)(P);
	float (*out_dx)(P), (*out_dy)(P), (*out_spread)(P), (*out_blur)(P);
	P (*tr_child)(P);
	P (*tr_transform)(P);
	void (*transform_to_matrix)(P, P);
	void (*matrix_to_float)(P, float *);
	void (*vec4_to_float)(P, float *);
	P (*op_child)(P);
	float (*op_opacity)(P);
	P (*cm_child)(P);
	P (*cm_matrix)(P);
	P (*cm_offset)(P);
	P (*rep_child)(P);
	const GRect *(*rep_child_bounds)(P);
	P (*clip_child)(P);
	const GRect *(*clip_clip)(P);
	P (*rclip_child)(P);
	const GRRect *(*rclip_clip)(P);
	P (*sh_child)(P);
	const GShadow *(*sh_get)(P, gsize);
	gsize (*sh_n)(P);
	P (*bl_bottom)(P), (*bl_top)(P);
	int (*bl_mode)(P);
	P (*xf_start)(P), (*xf_end)(P);
	float (*xf_progress)(P);
	P (*text_font)(P);
	const PGlyph *(*text_glyphs)(P, unsigned *);
	const GRGBA *(*text_color)(P);
	const GPoint *(*text_offset)(P);
	P (*blur_child)(P);
	float (*blur_radius)(P);
	P (*debug_child)(P);
	P (*mask_source)(P), (*mask_mask)(P);
	int (*mask_mode)(P);
	P (*fill_child)(P), (*fill_path)(P);
	int (*fill_rule)(P);
	P (*stroke_child)(P), (*stroke_path)(P), (*stroke_stroke)(P);
	float (*stroke_width)(P), (*stroke_miter)(P), (*stroke_dash_offset)(P);
	int (*stroke_cap)(P), (*stroke_join)(P);
	const float *(*stroke_dash)(P, gsize *);
	P (*sub_child)(P);
	P (*comp_child)(P), (*comp_mask)(P);
	int (*comp_op)(P);
	/* cairo node surfaces */
	unsigned char *(*ci_data)(P);
	int (*ci_width)(P), (*ci_height)(P), (*ci_stride)(P), (*ci_format)(P);
	P (*cs_reference)(P);
	void (*cs_destroy)(P);
	void (*cs_flush)(P);
	/* Pango fonts */
	P (*font_hb)(P);
	P (*font_describe_abs)(P);
	int (*desc_get_size)(P);
	void (*desc_free)(P);
	P (*hb_face)(P);
	P (*hb_face_ref)(P);
	P (*hb_face_blob)(P);
	unsigned (*hb_face_index)(P);
	unsigned (*hb_axes)(P, unsigned, unsigned *, void *); /* these two may be missing: no variable fonts then */
	const float *(*hb_coords)(P, unsigned *);
	const char *(*hb_blob_data)(P, unsigned *);
	void (*hb_blob_destroy)(P);
	/* GObject data, textures */
	unsigned (*quark)(const char *);
	P (*get_qdata)(P, unsigned);
	void (*set_qdata_full)(P, unsigned, P, void (*)(P));
	P (*bytes_new_static)(const void *, gsize);
	const void *(*bytes_get_data)(P, gsize *);
	int (*tex_format)(P);
	P (*dl_new)(P);
	void (*dl_set_format)(P, int);
	P (*dl_download_bytes)(P, gsize *);
	void (*dl_free)(P);
	const char *(*type_name)(P);
	/* the window's snapshot */
	void (*append_node)(P, P);
	P (*color_node_new)(const GRGBA *, const GRect *);
	P (*composite_node_new)(P, P, int);
	void (*node_unref)(P);
	P (*node_ref)(P);
	int (*opaque_rect)(P, GRect *);
	unsigned q_pic = 0, q_font = 0, q_live = 0, q_layer = 0;
};
Gsk gsk;
void *g_color_states[4]; /* GDK's color states, see col() */

bool gsk_ready()
{
	if (gsk.state)
		return gsk.state > 0;
	gsk.state = -1;
	if (!gtk_ready())
		return false;
	int missing = 0;
#define S(field, name) do { *(void **)&gsk.field = dlsym(RTLD_DEFAULT, name); if (!gsk.field) { missing++; fprintf(stderr, "atlskia: %s missing\n", name); } } while (0)
#define O(field, name) *(void **)&gsk.field = dlsym(RTLD_DEFAULT, name) /* optional */
	S(type, "gsk_render_node_get_node_type");
	S(bounds, "gsk_render_node_get_bounds");
	S(cont_n, "gsk_container_node_get_n_children");
	S(cont_child, "gsk_container_node_get_child");
	S(cairo_surface, "gsk_cairo_node_get_surface");
	S(color, "gsk_color_node_get_color");
	S(lin_start, "gsk_linear_gradient_node_get_start");
	S(lin_end, "gsk_linear_gradient_node_get_end");
	S(lin_stops, "gsk_linear_gradient_node_get_color_stops");
	S(rad_center, "gsk_radial_gradient_node_get_center");
	S(rad_h, "gsk_radial_gradient_node_get_hradius");
	S(rad_v, "gsk_radial_gradient_node_get_vradius");
	S(rad_start, "gsk_radial_gradient_node_get_start");
	S(rad_end, "gsk_radial_gradient_node_get_end");
	S(rad_stops, "gsk_radial_gradient_node_get_color_stops");
	S(con_center, "gsk_conic_gradient_node_get_center");
	S(con_rotation, "gsk_conic_gradient_node_get_rotation");
	S(con_stops, "gsk_conic_gradient_node_get_color_stops");
	S(border_outline, "gsk_border_node_get_outline");
	S(border_widths, "gsk_border_node_get_widths");
	S(border_colors, "gsk_border_node_get_colors");
	S(tex, "gsk_texture_node_get_texture");
	S(texs_tex, "gsk_texture_scale_node_get_texture");
	S(texs_filter, "gsk_texture_scale_node_get_filter");
	S(in_outline, "gsk_inset_shadow_node_get_outline");
	S(in_color, "gsk_inset_shadow_node_get_color");
	S(in_dx, "gsk_inset_shadow_node_get_dx");
	S(in_dy, "gsk_inset_shadow_node_get_dy");
	S(in_spread, "gsk_inset_shadow_node_get_spread");
	S(in_blur, "gsk_inset_shadow_node_get_blur_radius");
	S(out_outline, "gsk_outset_shadow_node_get_outline");
	S(out_color, "gsk_outset_shadow_node_get_color");
	S(out_dx, "gsk_outset_shadow_node_get_dx");
	S(out_dy, "gsk_outset_shadow_node_get_dy");
	S(out_spread, "gsk_outset_shadow_node_get_spread");
	S(out_blur, "gsk_outset_shadow_node_get_blur_radius");
	S(tr_child, "gsk_transform_node_get_child");
	S(tr_transform, "gsk_transform_node_get_transform");
	S(transform_to_matrix, "gsk_transform_to_matrix");
	S(matrix_to_float, "graphene_matrix_to_float");
	S(vec4_to_float, "graphene_vec4_to_float");
	S(op_child, "gsk_opacity_node_get_child");
	S(op_opacity, "gsk_opacity_node_get_opacity");
	S(cm_child, "gsk_color_matrix_node_get_child");
	S(cm_matrix, "gsk_color_matrix_node_get_color_matrix");
	S(cm_offset, "gsk_color_matrix_node_get_color_offset");
	S(rep_child, "gsk_repeat_node_get_child");
	S(rep_child_bounds, "gsk_repeat_node_get_child_bounds");
	S(clip_child, "gsk_clip_node_get_child");
	S(clip_clip, "gsk_clip_node_get_clip");
	S(rclip_child, "gsk_rounded_clip_node_get_child");
	S(rclip_clip, "gsk_rounded_clip_node_get_clip");
	S(sh_child, "gsk_shadow_node_get_child");
	S(sh_get, "gsk_shadow_node_get_shadow");
	S(sh_n, "gsk_shadow_node_get_n_shadows");
	S(bl_bottom, "gsk_blend_node_get_bottom_child");
	S(bl_top, "gsk_blend_node_get_top_child");
	S(bl_mode, "gsk_blend_node_get_blend_mode");
	S(xf_start, "gsk_cross_fade_node_get_start_child");
	S(xf_end, "gsk_cross_fade_node_get_end_child");
	S(xf_progress, "gsk_cross_fade_node_get_progress");
	S(text_font, "gsk_text_node_get_font");
	S(text_glyphs, "gsk_text_node_get_glyphs");
	S(text_color, "gsk_text_node_get_color");
	S(text_offset, "gsk_text_node_get_offset");
	S(blur_child, "gsk_blur_node_get_child");
	S(blur_radius, "gsk_blur_node_get_radius");
	S(debug_child, "gsk_debug_node_get_child");
	S(mask_source, "gsk_mask_node_get_source");
	S(mask_mask, "gsk_mask_node_get_mask");
	S(mask_mode, "gsk_mask_node_get_mask_mode");
	S(fill_child, "gsk_fill_node_get_child");
	S(fill_path, "gsk_fill_node_get_path");
	S(fill_rule, "gsk_fill_node_get_fill_rule");
	S(stroke_child, "gsk_stroke_node_get_child");
	S(stroke_path, "gsk_stroke_node_get_path");
	S(stroke_stroke, "gsk_stroke_node_get_stroke");
	S(stroke_width, "gsk_stroke_get_line_width");
	S(stroke_miter, "gsk_stroke_get_miter_limit");
	S(stroke_dash_offset, "gsk_stroke_get_dash_offset");
	S(stroke_cap, "gsk_stroke_get_line_cap");
	S(stroke_join, "gsk_stroke_get_line_join");
	S(stroke_dash, "gsk_stroke_get_dash");
	S(sub_child, "gsk_subsurface_node_get_child");
	O(comp_child, "gsk_composite_node_get_child");
	O(comp_mask, "gsk_composite_node_get_mask");
	O(comp_op, "gsk_composite_node_get_operator");
	O(composite_node_new, "gsk_composite_node_new");
	O(opaque_rect, "gsk_render_node_get_opaque_rect");
	S(ci_data, "cairo_image_surface_get_data");
	S(ci_width, "cairo_image_surface_get_width");
	S(ci_height, "cairo_image_surface_get_height");
	S(ci_stride, "cairo_image_surface_get_stride");
	S(ci_format, "cairo_image_surface_get_format");
	S(cs_reference, "cairo_surface_reference");
	S(cs_destroy, "cairo_surface_destroy");
	S(cs_flush, "cairo_surface_flush");
	S(font_hb, "pango_font_get_hb_font");
	S(font_describe_abs, "pango_font_describe_with_absolute_size");
	S(desc_get_size, "pango_font_description_get_size");
	S(desc_free, "pango_font_description_free");
	S(hb_face, "hb_font_get_face");
	S(hb_face_ref, "hb_face_reference");
	S(hb_face_blob, "hb_face_reference_blob");
	S(hb_face_index, "hb_face_get_index");
	S(hb_blob_data, "hb_blob_get_data");
	S(hb_blob_destroy, "hb_blob_destroy");
	S(quark, "g_quark_from_static_string");
	S(get_qdata, "g_object_get_qdata");
	S(set_qdata_full, "g_object_set_qdata_full");
	S(bytes_new_static, "g_bytes_new_static");
	S(bytes_get_data, "g_bytes_get_data");
	S(tex_format, "gdk_texture_get_format");
	S(dl_new, "gdk_texture_downloader_new");
	S(dl_set_format, "gdk_texture_downloader_set_format");
	S(dl_download_bytes, "gdk_texture_downloader_download_bytes");
	S(dl_free, "gdk_texture_downloader_free");
	S(type_name, "g_type_name_from_instance");
	S(append_node, "gtk_snapshot_append_node");
	S(color_node_new, "gsk_color_node_new");
	S(node_unref, "gsk_render_node_unref");
	S(node_ref, "gsk_render_node_ref");
#undef S
#undef O
	if (missing)
		return false;
	*(void **)&gsk.hb_axes = dlsym(RTLD_DEFAULT, "hb_ot_var_get_axis_infos");
	*(void **)&gsk.hb_coords = dlsym(RTLD_DEFAULT, "hb_font_get_var_coords_design");
	const char *states[4] = {"gdk_color_state_get_srgb", "gdk_color_state_get_srgb_linear", "gdk_color_state_get_rec2100_pq",
	                         "gdk_color_state_get_rec2100_linear"};
	for (int i = 0; i < 4; i++) {
		P (*get)() = (P (*)())dlsym(RTLD_DEFAULT, states[i]);
		g_color_states[i] = get ? get() : nullptr;
	}
	gsk.q_pic = gsk.quark("atlskia-picture");
	gsk.q_live = gsk.quark("atl-skia-live");
	gsk.q_layer = gsk.quark("atl-skia-layer");
	gsk.q_font = gsk.quark("atlskia-font");
	gsk.state = 1;
	return true;
}

/* ---- GDK textures without a copy: a GdkMemoryTexture in a format Skia reads hands over its own bytes ---- */

sk_sp<SkImage> shared_image(void *texture, int w, int h)
{
	if (gsk.state != 1 || w <= 0 || h <= 0)
		return nullptr;
	const char *tn = gsk.type_name(texture);
	if (!tn || strcmp(tn, "GdkMemoryTexture"))
		return nullptr; /* a GL or dmabuf texture: downloaded (copied) by the caller */
	int fmt = gsk.tex_format(texture);
	SkColorType ct;
	SkAlphaType at;
	switch (fmt) { /* GdkMemoryFormat */
	case 0: ct = kBGRA_8888_SkColorType; at = kPremul_SkAlphaType; break;
	case 2: ct = kRGBA_8888_SkColorType; at = kPremul_SkAlphaType; break;
	case 3: ct = kBGRA_8888_SkColorType; at = kUnpremul_SkAlphaType; break;
	case 5: ct = kRGBA_8888_SkColorType; at = kUnpremul_SkAlphaType; break;
	default: return nullptr;
	}
	P dl = gsk.dl_new(texture);
	if (!dl)
		return nullptr;
	gsk.dl_set_format(dl, fmt); /* the texture's own format: GTK returns its bytes, no conversion */
	gsize stride = 0;
	P bytes = gsk.dl_download_bytes(dl, &stride);
	gsk.dl_free(dl);
	if (!bytes)
		return nullptr;
	gsize size = 0;
	const void *data = gsk.bytes_get_data(bytes, &size);
	if (!data || size < stride * (gsize)h || stride < (gsize)w * 4) {
		gtk.bytes_unref(bytes);
		return nullptr;
	}
	SkPixmap pm(SkImageInfo::Make(w, h, ct, at), data, stride);
	return SkImages::RasterFromPixmap(pm, [](const void *, void *b) { gtk.bytes_unref(b); }, bytes);
}

/* ---- views' pictures: a 1x1 texture GTK keeps in the view's render node, carrying its recording ---- */

void pic_unref(P p) { ((SkDrawable *)p)->unref(); }

void append_picture(Ctx *c, void *snapshot, sk_sp<SkDrawable> pic, SkIRect at)
{
	static const uint32_t clear = 0;
	P bytes = gsk.bytes_new_static(&clear, 4);
	P tex = gtk.memory_texture_new(1, 1, G_MEMORY_B8G8R8A8_PREMULTIPLIED, bytes, 4);
	gtk.bytes_unref(bytes);
	if (!tex)
		return;
	gsk.set_qdata_full(tex, gsk.q_pic, pic.release(), pic_unref);
	if (c->live)
		gsk.set_qdata_full(tex, gsk.q_live, (P)1, nullptr);
	GRect r = {(float)at.fLeft, (float)at.fTop, (float)at.width(), (float)at.height()};
	gtk.snapshot_append_texture(snapshot, tex, &r);
	gtk.object_unref(tex);
}

/* ---- a view with a layer (View.setLayerType): the same kind of texture, carrying the view's render node and the
 * layer's paint (WrapperWidget.c wrapper_widget_snapshot_layer) ---- */

struct ViewLayer { P node; SkPaint paint; };

EXPORT unsigned atlskia_blends(void) { return g_blends; }

EXPORT void atlskia_append_layer(void *snapshot, void *node, int w, int h, const float *fp, const int *ip)
{
	static const uint32_t clear = 0;
	P bytes = gsk.bytes_new_static(&clear, 4);
	P tex = gtk.memory_texture_new(1, 1, G_MEMORY_B8G8R8A8_PREMULTIPLIED, bytes, 4);
	gtk.bytes_unref(bytes);
	if (!tex)
		return;
	ViewLayer *l = new ViewLayer{gsk.node_ref(node), SkPaint()};
	if (fp && ip)
		layer_paint(&l->paint, fp, ip);
	gsk.set_qdata_full(tex, gsk.q_layer, l, [](P p) {
		gsk.node_unref(((ViewLayer *)p)->node);
		delete (ViewLayer *)p;
	});
	gsk.set_qdata_full(tex, gsk.q_live, (P)1, nullptr); /* what is live in it is not looked for */
	GRect r = {0, 0, (float)w, (float)h};
	gtk.snapshot_append_texture(snapshot, tex, &r);
	gtk.object_unref(tex);
}

/* ---- typefaces of Pango fonts: the font file Pango uses (its HarfBuzz face), at the size Pango uses ---- */

struct FontInfo { sk_sp<SkTypeface> tf; float size; bool bold; float skew; }; /* bold, skew: made from a font without such a face */
std::unordered_map<void *, sk_sp<SkTypeface>> g_hb_faces; /* hb_face_t (one reference held) -> typeface */

void font_info_free(P p) { delete (FontInfo *)p; }

FontInfo *font_info(P font)
{
	FontInfo *fi = (FontInfo *)gsk.get_qdata(font, gsk.q_font);
	if (fi)
		return fi;
	fi = new FontInfo{nullptr, 0, false, 0};
	P desc = gsk.font_describe_abs(font);
	if (desc) {
		fi->size = gsk.desc_get_size(desc) / 1024.0f; /* absolute size: device pixels in Pango units */
		gsk.desc_free(desc);
	}
	P hbf = gsk.font_hb(font);
	P face = hbf ? gsk.hb_face(hbf) : nullptr;
	if (face) {
		auto it = g_hb_faces.find(face);
		if (it != g_hb_faces.end()) {
			fi->tf = it->second;
		} else {
			P blob = gsk.hb_face_blob(face);
			unsigned len = 0;
			const char *data = blob ? gsk.hb_blob_data(blob, &len) : nullptr;
			if (data && len && g_fontmgr) {
				struct Rel { void (*destroy)(P); P blob; };
				Rel *rel = new Rel{gsk.hb_blob_destroy, blob};
				sk_sp<SkData> d = SkData::MakeWithProc(data, len, [](const void *, void *ctx) {
					Rel *r = (Rel *)ctx;
					r->destroy(r->blob);
					delete r;
				}, rel);
				fi->tf = g_fontmgr->makeFromData(d, (int)gsk.hb_face_index(face));
			} else if (blob) {
				gsk.hb_blob_destroy(blob);
			}
			gsk.hb_face_ref(face);
			g_hb_faces[face] = fi->tf;
		}
	}
	/* a variable font has all its weights and widths in one file: the ones this Pango font stands for */
	unsigned nc = 0;
	const float *coords = fi->tf && gsk.hb_axes && gsk.hb_coords ? gsk.hb_coords(hbf, &nc) : nullptr;
	if (coords && nc) {
		struct Axis { unsigned index, tag, name, flags; float min, def, max; unsigned reserved; }; /* hb_ot_var_axis_info_t */
		static_assert(sizeof(Axis) == 32, "hb_ot_var_axis_info_t");
		Axis axes[16];
		unsigned n = 16;
		gsk.hb_axes(face, 0, &n, axes);
		SkFontArguments::VariationPosition::Coordinate at[16];
		if (n > nc)
			n = nc;
		for (unsigned i = 0; i < n; i++)
			at[i] = {axes[i].tag, coords[i]};
		sk_sp<SkTypeface> v = fi->tf->makeClone(SkFontArguments().setVariationDesignPosition({at, (int)n}));
		if (v)
			fi->tf = v;
	}
	/* what fontconfig's rules add to a font that has no bold or no slanted face */
	static P (*get_pattern)(P) = (P (*)(P))dlsym(RTLD_DEFAULT, "pango_fc_font_get_pattern");
	static int (*get_bool)(P, const char *, int, int *) = (int (*)(P, const char *, int, int *))dlsym(RTLD_DEFAULT, "FcPatternGetBool");
	static int (*get_matrix)(P, const char *, int, double **) = (int (*)(P, const char *, int, double **))dlsym(RTLD_DEFAULT, "FcPatternGetMatrix");
	P pattern = get_pattern && get_bool && get_matrix ? get_pattern(font) : nullptr;
	int bold = 0;
	double *m = nullptr; /* FcMatrix: xx, xy, yx, yy */
	if (pattern && !get_bool(pattern, "embolden", 0, &bold))
		fi->bold = bold != 0;
	if (pattern && !get_matrix(pattern, "matrix", 0, &m) && m && m[0] != 0)
		fi->skew = (float)(-m[1] / m[0]);
	if (!fi->tf)
		fi->tf = g_typeface;
	gsk.set_qdata_full(font, gsk.q_font, fi, font_info_free);
	return fi;
}

/* ---- cairo node surfaces: wrapped without a copy, kept while they are drawn (GPU uploads are cached by image) ---- */

struct CairoImage { sk_sp<SkImage> img; unsigned long frame; };
std::unordered_map<void *, CairoImage> g_cairo_images;
unsigned long g_root_frame = 0;

sk_sp<SkImage> image_for_cairo(P surface)
{
	auto it = g_cairo_images.find(surface);
	if (it != g_cairo_images.end()) {
		it->second.frame = g_root_frame;
		return it->second.img;
	}
	gsk.cs_flush(surface);
	unsigned char *data = gsk.ci_data(surface);
	int w = gsk.ci_width(surface), h = gsk.ci_height(surface), stride = gsk.ci_stride(surface);
	if (!data || w <= 0 || h <= 0 || gsk.ci_format(surface) != 0 /* CAIRO_FORMAT_ARGB32 */)
		return nullptr;
	SkPixmap pm(SkImageInfo::Make(w, h, kBGRA_8888_SkColorType, kPremul_SkAlphaType), data, stride);
	gsk.cs_reference(surface);
	sk_sp<SkImage> img = SkImages::RasterFromPixmap(pm, [](const void *, void *s) { gsk.cs_destroy(s); }, surface);
	if (img)
		g_cairo_images[surface] = {img, g_root_frame};
	return img;
}

void cairo_images_age()
{
	for (auto it = g_cairo_images.begin(); it != g_cairo_images.end();) {
		if (g_root_frame - it->second.frame > 2)
			it = g_cairo_images.erase(it);
		else
			++it;
	}
}

/* ---- render nodes -> Skia ---- */

/* glyphs and antialiased edges may reach this far out of their node's bounds */
constexpr float DAMAGE_EDGE = 3;

struct Frame {
	SkCanvas *k;
	std::vector<SkIRect> holes; /* device rects a composite node cleared: video planes show through them */
	int scale;
	unsigned nodes = 0, pictures = 0, unknown = 0;
	bool partial = false; /* only the changed area is drawn (the canvas is clipped to it) */
	bool record = false;  /* into a recording: nothing is left out, its clip is not the screen's */
};

/* GTK 4.16+ keeps node colors as GdkColor (a GdkColorState pointer, then the four floats), and some getters (text
 * nodes in 4.18) hand out a pointer to that instead of a GdkRGBA: black text read as transparent, white as cyan.
 * A color that starts with one of GDK's color states is read as a GdkColor. */
SkColor4f col(const GRGBA *c)
{
	if (!c)
		return {0, 0, 0, 0};
	void *cs = *(void *const *)c;
	for (void *k : g_color_states) {
		if (k && cs == k) {
			const float *v = (const float *)((const char *)c + sizeof(void *));
			return {v[0], v[1], v[2], v[3]};
		}
	}
	return {c->r, c->g, c->b, c->a};
}
SkRect rect(const GRect *r) { return SkRect::MakeXYWH(r->x, r->y, r->w, r->h); }

SkRRect rrect(const GRRect *r)
{
	SkVector radii[4];
	for (int i = 0; i < 4; i++)
		radii[i] = {r->corner[i].w, r->corner[i].h};
	SkRRect rr;
	rr.setRectRadii(rect(&r->bounds), radii);
	return rr;
}

void draw_node(Frame &f, P node);

SkGradient gradient(const GStop *stops, gsize n, bool repeat, float from = 0, float to = 1)
{
	static thread_local std::vector<SkColor4f> cs;
	static thread_local std::vector<float> ps;
	cs.resize(n);
	ps.resize(n);
	for (gsize i = 0; i < n; i++) {
		cs[i] = col(&stops[i].color);
		ps[i] = from + stops[i].offset * (to - from);
	}
	SkGradient::Interpolation in;
	in.fInPremul = SkGradient::Interpolation::InPremul::kYes; /* CSS gradients mix premultiplied colors */
	return SkGradient(SkGradient::Colors(SkSpan<const SkColor4f>(cs.data(), n), SkSpan<const float>(ps.data(), n),
	                                     repeat ? SkTileMode::kRepeat : SkTileMode::kClamp), in);
}

SkBlendMode blend_mode(int m)
{
	static const SkBlendMode map[] = {SkBlendMode::kSrcOver, SkBlendMode::kMultiply, SkBlendMode::kScreen,
	                                  SkBlendMode::kOverlay, SkBlendMode::kDarken, SkBlendMode::kLighten,
	                                  SkBlendMode::kColorDodge, SkBlendMode::kColorBurn, SkBlendMode::kHardLight,
	                                  SkBlendMode::kSoftLight, SkBlendMode::kDifference, SkBlendMode::kExclusion,
	                                  SkBlendMode::kColor, SkBlendMode::kHue, SkBlendMode::kSaturation,
	                                  SkBlendMode::kLuminosity};
	return m >= 0 && m < 16 ? map[m] : SkBlendMode::kSrcOver;
}

SkBlendMode porter_duff(int op)
{
	static const SkBlendMode map[] = {SkBlendMode::kSrc, SkBlendMode::kDst, SkBlendMode::kSrcOver,
	                                  SkBlendMode::kDstOver, SkBlendMode::kSrcIn, SkBlendMode::kDstIn,
	                                  SkBlendMode::kSrcOut, SkBlendMode::kDstOut, SkBlendMode::kSrcATop,
	                                  SkBlendMode::kDstATop, SkBlendMode::kXor, SkBlendMode::kClear};
	return op >= 0 && op < 12 ? map[op] : SkBlendMode::kSrcOver;
}

float sigma(float blur_radius) { return blur_radius / 2.0f; } /* GSK's blur radius is twice the Gaussian's sigma */

void draw_texture(Frame &f, P texture, const SkRect &dst, const SkSamplingOptions &so)
{
	SkDrawable *pic = (SkDrawable *)gsk.get_qdata(texture, gsk.q_pic);
	if (pic) {
		f.pictures++;
		f.k->save();
		f.k->clipRect(dst);
		f.k->drawDrawable(pic);
		f.k->restore();
		return;
	}
	if (ViewLayer *l = (ViewLayer *)gsk.get_qdata(texture, gsk.q_layer)) {
		f.k->save();
		f.k->clipRect(dst);
		f.k->saveLayer(&dst, &l->paint);
		draw_node(f, l->node);
		f.k->restore();
		f.k->restore();
		return;
	}
	if (sk_sp<SkImage> img = image_to_draw(f.k, texture))
		f.k->drawImageRect(img, dst, so);
}

void draw_border(Frame &f, P node)
{
	SkRRect outer = rrect(gsk.border_outline(node));
	const float *w = gsk.border_widths(node); /* top, right, bottom, left */
	const GRGBA *c = gsk.border_colors(node);
	SkRect o = outer.rect();
	SkRect i = SkRect::MakeLTRB(o.fLeft + w[3], o.fTop + w[0], o.fRight - w[1], o.fBottom - w[2]);
	SkRRect inner;
	if (i.isEmpty()) {
		inner.setEmpty();
	} else {
		SkVector r[4] = {outer.radii(SkRRect::kUpperLeft_Corner), outer.radii(SkRRect::kUpperRight_Corner),
		                 outer.radii(SkRRect::kLowerRight_Corner), outer.radii(SkRRect::kLowerLeft_Corner)};
		r[0] = {std::max(0.f, r[0].fX - w[3]), std::max(0.f, r[0].fY - w[0])};
		r[1] = {std::max(0.f, r[1].fX - w[1]), std::max(0.f, r[1].fY - w[0])};
		r[2] = {std::max(0.f, r[2].fX - w[1]), std::max(0.f, r[2].fY - w[2])};
		r[3] = {std::max(0.f, r[3].fX - w[3]), std::max(0.f, r[3].fY - w[2])};
		inner.setRectRadii(i, r);
	}
	SkPaint p;
	p.setAntiAlias(true);
	bool same = true;
	for (int s = 1; s < 4; s++)
		same = same && !memcmp(&c[s], &c[0], sizeof(GRGBA));
	if (same) {
		if (c[0].a <= 0)
			return;
		p.setColor4f(col(&c[0]));
		if (inner.isEmpty())
			f.k->drawRRect(outer, p);
		else
			f.k->drawDRRect(outer, inner, p);
		return;
	}
	/* sides of different colors: each side is the ring clipped to its trapezoid (outer edge to inner edge) */
	SkRect in = inner.isEmpty() ? SkRect::MakeXYWH(o.centerX(), o.centerY(), 0, 0) : i;
	SkPoint quads[4][4] = {
	    {{o.fLeft, o.fTop}, {o.fRight, o.fTop}, {in.fRight, in.fTop}, {in.fLeft, in.fTop}},
	    {{o.fRight, o.fTop}, {o.fRight, o.fBottom}, {in.fRight, in.fBottom}, {in.fRight, in.fTop}},
	    {{o.fRight, o.fBottom}, {o.fLeft, o.fBottom}, {in.fLeft, in.fBottom}, {in.fRight, in.fBottom}},
	    {{o.fLeft, o.fBottom}, {o.fLeft, o.fTop}, {in.fLeft, in.fTop}, {in.fLeft, in.fBottom}}};
	for (int s = 0; s < 4; s++) {
		if (w[s] <= 0 || c[s].a <= 0)
			continue;
		f.k->save();
		f.k->clipPath(SkPath::Polygon(SkSpan<const SkPoint>(quads[s], 4), true), true);
		p.setColor4f(col(&c[s]));
		if (inner.isEmpty())
			f.k->drawRRect(outer, p);
		else
			f.k->drawDRRect(outer, inner, p);
		f.k->restore();
	}
}

void draw_outset_shadow(Frame &f, P node)
{
	const GRRect *gr = gsk.out_outline(node);
	SkRRect outline = rrect(gr);
	float dx = gsk.out_dx(node), dy = gsk.out_dy(node), spread = gsk.out_spread(node), blur = gsk.out_blur(node);
	SkRRect s = outline;
	s.offset(dx, dy);
	if (spread > 0)
		s.outset(spread, spread);
	else if (spread < 0)
		s.inset(-spread, -spread);
	SkPaint p;
	p.setAntiAlias(true);
	p.setColor4f(col(gsk.out_color(node)));
	if (blur > 0)
		p.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, sigma(blur)));
	f.k->save();
	f.k->clipRRect(outline, SkClipOp::kDifference, true);
	f.k->drawRRect(s, p);
	f.k->restore();
}

void draw_inset_shadow(Frame &f, P node)
{
	SkRRect outline = rrect(gsk.in_outline(node));
	float dx = gsk.in_dx(node), dy = gsk.in_dy(node), spread = gsk.in_spread(node), blur = gsk.in_blur(node);
	SkRRect hole = outline;
	hole.offset(dx, dy);
	if (spread > 0)
		hole.inset(spread, spread);
	else if (spread < 0)
		hole.outset(-spread, -spread);
	SkRect big = outline.rect();
	float grow = 3 * blur + fabsf(dx) + fabsf(dy) + fabsf(spread) + 1;
	big.outset(grow, grow);
	SkPaint p;
	p.setAntiAlias(true);
	p.setColor4f(col(gsk.in_color(node)));
	if (blur > 0)
		p.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, sigma(blur)));
	f.k->save();
	f.k->clipRRect(outline, true);
	if (hole.isEmpty())
		f.k->drawRect(big, p);
	else
		f.k->drawDRRect(SkRRect::MakeRect(big), hole, p);
	f.k->restore();
}

/* glyphs of a Pango font, placed as Pango placed them from (0, 0) on */
sk_sp<SkTextBlob> glyph_blob(P pfont, const PGlyph *g, unsigned n)
{
	FontInfo *fi = font_info(pfont);
	if (!fi->tf || fi->size <= 0)
		return nullptr;
	static thread_local std::vector<SkGlyphID> ids;
	static thread_local std::vector<SkPoint> pos;
	ids.clear();
	pos.clear();
	float x = 0;
	for (unsigned i = 0; i < n; i++) {
		uint32_t id = g[i].glyph;
		/* PANGO_GLYPH_EMPTY and PANGO_GLYPH_UNKNOWN_FLAG glyphs (hex boxes) draw nothing here */
		if (id != 0x0FFFFFFF && !(id & 0x10000000) && id <= 0xFFFF) {
			ids.push_back((SkGlyphID)id);
			pos.push_back({x + g[i].x_offset / 1024.0f, g[i].y_offset / 1024.0f});
		}
		x += g[i].width / 1024.0f;
	}
	if (ids.empty())
		return nullptr;
	SkFont font(fi->tf, fi->size);
	font.setEmbolden(fi->bold);
	font.setSkewX(fi->skew);
	font.setSubpixel(true);
	font.setEdging(SkFont::Edging::kAntiAlias);
	font.setHinting(SkFontHinting::kSlight);
	SkTextBlobBuilder b;
	const auto &run = b.allocRunPos(font, (int)ids.size());
	memcpy(run.glyphs, ids.data(), ids.size() * sizeof(SkGlyphID));
	memcpy(run.points(), pos.data(), pos.size() * sizeof(SkPoint));
	return b.make();
}

void draw_text(Frame &f, P node)
{
	unsigned n = 0;
	const PGlyph *g = gsk.text_glyphs(node, &n);
	P pfont = gsk.text_font(node);
	if (!g || !n || !pfont)
		return;
	sk_sp<SkTextBlob> blob = glyph_blob(pfont, g, n);
	if (!blob)
		return;
	const GPoint *off = gsk.text_offset(node);
	SkPaint p;
	p.setAntiAlias(true);
	p.setColor4f(col(gsk.text_color(node)));
	f.k->drawTextBlob(blob, off->x, off->y, p);
}

bool is_color(P node, SkColor4f *c)
{
	if (gsk.type(node) != N_COLOR)
		return false;
	*c = col(gsk.color(node));
	return true;
}

void draw_node(Frame &f, P node)
{
	if (!node)
		return;
	SkCanvas *k = f.k;
	GRect gb;
	gsk.bounds(node, &gb);
	SkRect b = rect(&gb);
	int type = gsk.type(node);
	if (f.record ? false : f.partial ? k->quickReject(b.makeOutset(DAMAGE_EDGE, DAMAGE_EDGE)) : type != N_CONTAINER && k->quickReject(b))
		return;
	f.nodes++;
	switch (type) {
	case N_CONTAINER: {
		unsigned n = gsk.cont_n(node);
		for (unsigned i = 0; i < n; i++)
			draw_node(f, gsk.cont_child(node, i));
		break;
	}
	case N_COLOR: {
		SkPaint p;
		p.setColor4f(col(gsk.color(node)));
		k->drawRect(b, p);
		break;
	}
	case N_LINEAR:
	case N_REP_LINEAR: {
		gsize n = 0;
		const GStop *st = gsk.lin_stops(node, &n);
		const GPoint *s = gsk.lin_start(node), *e = gsk.lin_end(node);
		if (n < 2)
			break;
		SkPoint pts[2] = {{s->x, s->y}, {e->x, e->y}};
		SkPaint p;
		p.setShader(SkShaders::LinearGradient(pts, gradient(st, n, type == N_REP_LINEAR), nullptr));
		k->drawRect(b, p);
		break;
	}
	case N_RADIAL:
	case N_REP_RADIAL: {
		gsize n = 0;
		const GStop *st = gsk.rad_stops(node, &n);
		const GPoint *c = gsk.rad_center(node);
		float h = gsk.rad_h(node), v = gsk.rad_v(node);
		if (n < 2 || h <= 0 || v <= 0)
			break;
		SkMatrix lm = SkMatrix::Translate(c->x, c->y) * SkMatrix::Scale(1, v / h) * SkMatrix::Translate(-c->x, -c->y);
		SkPaint p;
		p.setShader(SkShaders::RadialGradient({c->x, c->y}, h,
		                                      gradient(st, n, type == N_REP_RADIAL, gsk.rad_start(node), gsk.rad_end(node)), &lm));
		k->drawRect(b, p);
		break;
	}
	case N_CONIC: {
		gsize n = 0;
		const GStop *st = gsk.con_stops(node, &n);
		const GPoint *c = gsk.con_center(node);
		if (n < 2)
			break;
		SkMatrix lm = SkMatrix::RotateDeg(gsk.con_rotation(node) - 90, {c->x, c->y}); /* GSK starts at 12 o'clock */
		SkPaint p;
		p.setShader(SkShaders::SweepGradient({c->x, c->y}, 0, 360, gradient(st, n, false), &lm));
		k->drawRect(b, p);
		break;
	}
	case N_BORDER:
		draw_border(f, node);
		break;
	case N_TEXTURE:
		draw_texture(f, gsk.tex(node), b, SkSamplingOptions(SkFilterMode::kLinear));
		break;
	case N_TEXTURE_SCALE: {
		int fl = gsk.texs_filter(node); /* GskScalingFilter: linear, nearest, trilinear */
		SkSamplingOptions so = fl == 1 ? SkSamplingOptions(SkFilterMode::kNearest)
		                     : fl == 2 ? SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear)
		                               : SkSamplingOptions(SkFilterMode::kLinear);
		draw_texture(f, gsk.texs_tex(node), b, so);
		break;
	}
	case N_INSET:
		draw_inset_shadow(f, node);
		break;
	case N_OUTSET:
		draw_outset_shadow(f, node);
		break;
	case N_TRANSFORM: {
		alignas(16) unsigned char gm[64];
		float m[16];
		gsk.transform_to_matrix(gsk.tr_transform(node), gm);
		gsk.matrix_to_float(gm, m);
		k->save();
		k->concat(SkM44::ColMajor(m));
		draw_node(f, gsk.tr_child(node));
		k->restore();
		break;
	}
	case N_OPACITY: {
		float a = gsk.op_opacity(node);
		if (a <= 0)
			break;
		if (a >= 1) {
			draw_node(f, gsk.op_child(node));
			break;
		}
		k->saveLayerAlphaf(&b, a);
		draw_node(f, gsk.op_child(node));
		k->restore();
		break;
	}
	case N_COLOR_MATRIX: {
		alignas(16) float gm[16], go[4];
		float m[16], o[4], cm[20];
		memcpy(gm, gsk.cm_matrix(node), sizeof gm);
		memcpy(go, gsk.cm_offset(node), sizeof go);
		gsk.matrix_to_float(gm, m);
		gsk.vec4_to_float(go, o);
		/* GSK: out = M * in + offset with M read column-major (out_r = sum over c of m[c*4 + r] * in_c) */
		for (int r = 0; r < 4; r++) {
			for (int c = 0; c < 4; c++)
				cm[r * 5 + c] = m[c * 4 + r];
			cm[r * 5 + 4] = o[r];
		}
		SkPaint p;
		p.setColorFilter(SkColorFilters::Matrix(cm));
		k->saveLayer(&b, &p);
		draw_node(f, gsk.cm_child(node));
		k->restore();
		break;
	}
	case N_REPEAT: {
		SkRect cb = rect(gsk.rep_child_bounds(node));
		if (cb.isEmpty())
			break;
		SkPictureRecorder rec;
		Frame sub = f;
		sub.k = rec.beginRecording(cb);
		draw_node(sub, gsk.rep_child(node));
		f.nodes = sub.nodes;
		f.pictures = sub.pictures;
		sk_sp<SkPicture> pic = rec.finishRecordingAsPicture();
		SkPaint p;
		p.setShader(pic->makeShader(SkTileMode::kRepeat, SkTileMode::kRepeat, SkFilterMode::kLinear, nullptr, &cb));
		k->drawRect(b, p);
		break;
	}
	case N_CLIP: {
		k->save();
		k->clipRect(rect(gsk.clip_clip(node)), true);
		draw_node(f, gsk.clip_child(node));
		k->restore();
		break;
	}
	case N_ROUNDED_CLIP: {
		k->save();
		k->clipRRect(rrect(gsk.rclip_clip(node)), true);
		draw_node(f, gsk.rclip_child(node));
		k->restore();
		break;
	}
	case N_SHADOW: {
		P child = gsk.sh_child(node);
		gsize n = gsk.sh_n(node);
		for (gsize i = 0; i < n; i++) {
			const GShadow *s = gsk.sh_get(node, i);
			SkPaint p;
			SkColor4f c = col(&s->color);
			p.setImageFilter(SkImageFilters::DropShadowOnly(s->dx, s->dy, sigma(s->radius), sigma(s->radius), c, nullptr, nullptr));
			k->saveLayer(&b, &p);
			draw_node(f, child);
			k->restore();
		}
		draw_node(f, child);
		break;
	}
	case N_BLEND: {
		k->saveLayer(&b, nullptr);
		draw_node(f, gsk.bl_bottom(node));
		SkPaint p;
		p.setBlendMode(blend_mode(gsk.bl_mode(node)));
		k->saveLayer(&b, &p);
		draw_node(f, gsk.bl_top(node));
		k->restore();
		k->restore();
		break;
	}
	case N_CROSS_FADE: {
		float t = gsk.xf_progress(node);
		k->saveLayer(&b, nullptr);
		k->saveLayerAlphaf(&b, 1 - t);
		draw_node(f, gsk.xf_start(node));
		k->restore();
		SkPaint p;
		p.setAlphaf(t);
		p.setBlendMode(SkBlendMode::kPlus);
		k->saveLayer(&b, &p);
		draw_node(f, gsk.xf_end(node));
		k->restore();
		k->restore();
		break;
	}
	case N_TEXT:
		draw_text(f, node);
		break;
	case N_BLUR: {
		float r = gsk.blur_radius(node);
		if (r <= 0) {
			draw_node(f, gsk.blur_child(node));
			break;
		}
		SkPaint p;
		p.setImageFilter(SkImageFilters::Blur(sigma(r), sigma(r), SkTileMode::kDecal, nullptr));
		k->saveLayer(&b, &p);
		draw_node(f, gsk.blur_child(node));
		k->restore();
		break;
	}
	case N_DEBUG:
		draw_node(f, gsk.debug_child(node));
		break;
	case N_MASK: {
		int mode = gsk.mask_mode(node); /* alpha, inverted alpha, luminance, inverted luminance */
		k->saveLayer(&b, nullptr);
		draw_node(f, gsk.mask_source(node));
		SkPaint p;
		p.setBlendMode(mode == 1 || mode == 3 ? SkBlendMode::kDstOut : SkBlendMode::kDstIn);
		if (mode >= 2)
			p.setColorFilter(SkLumaColorFilter::Make());
		k->saveLayer(&b, &p);
		draw_node(f, gsk.mask_mask(node));
		k->restore();
		k->restore();
		break;
	}
	case N_FILL: {
		SkPath path;
		if (!skpath_from_gsk(gsk.fill_path(node), gsk.fill_rule(node), &path))
			break;
		P child = gsk.fill_child(node);
		SkColor4f c;
		if (is_color(child, &c)) {
			SkPaint p;
			p.setAntiAlias(true);
			p.setColor4f(c);
			k->save();
			GRect cb;
			gsk.bounds(child, &cb);
			k->clipRect(rect(&cb));
			k->drawPath(path, p);
			k->restore();
		} else {
			k->save();
			k->clipPath(path, true);
			draw_node(f, child);
			k->restore();
		}
		break;
	}
	case N_STROKE: {
		SkPath path;
		if (!skpath_from_gsk(gsk.stroke_path(node), 0, &path))
			break;
		P st = gsk.stroke_stroke(node);
		SkPaint p;
		p.setAntiAlias(true);
		p.setStyle(SkPaint::kStroke_Style);
		p.setStrokeWidth(gsk.stroke_width(st));
		p.setStrokeMiter(gsk.stroke_miter(st));
		static const SkPaint::Cap caps[] = {SkPaint::kButt_Cap, SkPaint::kRound_Cap, SkPaint::kSquare_Cap};
		static const SkPaint::Join joins[] = {SkPaint::kMiter_Join, SkPaint::kRound_Join, SkPaint::kBevel_Join};
		int cap = gsk.stroke_cap(st), join = gsk.stroke_join(st);
		p.setStrokeCap(caps[cap >= 0 && cap < 3 ? cap : 0]);
		p.setStrokeJoin(joins[join >= 0 && join < 3 ? join : 0]);
		gsize nd = 0;
		const float *dash = gsk.stroke_dash(st, &nd);
		if (dash && nd >= 2) {
			std::vector<float> d(dash, dash + nd);
			if (d.size() % 2)
				d.insert(d.end(), dash, dash + nd);
			p.setPathEffect(SkDashPathEffect::Make(SkSpan<const float>(d.data(), d.size()), gsk.stroke_dash_offset(st)));
		}
		P child = gsk.stroke_child(node);
		SkColor4f c;
		if (is_color(child, &c)) {
			p.setColor4f(c);
			k->drawPath(path, p);
		} else {
			SkPath outline = skpathutils::FillPathWithPaint(path, p);
			k->save();
			k->clipPath(outline, true);
			draw_node(f, child);
			k->restore();
		}
		break;
	}
	case N_SUBSURFACE: /* an offloaded texture (TextureView, SurfaceView): drawn in place */
		draw_node(f, gsk.sub_child(node));
		break;
	case N_CAIRO: {
		P s = gsk.cairo_surface(node);
		sk_sp<SkImage> img = s ? image_for_cairo(s) : nullptr;
		if (img)
			k->drawImageRect(img, b, SkSamplingOptions(SkFilterMode::kLinear));
		break;
	}
	case N_GL_SHADER: /* deprecated GL shaders: nothing to draw them with */
		f.unknown++;
		break;
	case N_COMPOSITE: {
		if (!gsk.comp_op) {
			f.unknown++;
			break;
		}
		int op = gsk.comp_op(node);
		P mask = gsk.comp_mask(node);
		GRect mb;
		gsk.bounds(mask, &mb);
		SkRect mr = rect(&mb);
		if (op == 11 /* GSK_PORTER_DUFF_CLEAR */) {
			/* a video hole: cleared here, and again in GTK's snapshot below the window's texture */
			SkIRect dev = k->getTotalMatrix().mapRect(mr).roundOut();
			if (dev.intersect(k->getDeviceClipBounds()))
				f.holes.push_back(dev);
			SkPaint p;
			p.setBlendMode(SkBlendMode::kClear);
			k->drawRect(mr, p);
			break;
		}
		SkPaint p;
		p.setBlendMode(porter_duff(op));
		k->saveLayer(&mr, &p);
		draw_node(f, gsk.comp_child(node));
		SkPaint mp;
		mp.setBlendMode(SkBlendMode::kDstIn);
		k->saveLayer(&mr, &mp);
		draw_node(f, mask);
		k->restore();
		k->restore();
		break;
	}
	default:
		f.unknown++;
		break;
	}
}

/* ---- what changed between two frames of a window ----
 * GTK keeps the render node of a widget that was not drawn again, so two frames share most of their nodes and comparing
 * the trees is cheap: the same node is the same picture, and only where nodes differ the pixels do. The exception are
 * views' pictures that hold live references (Compose's layers, video marks): g_live_gen counts their changes. */
struct Damage {
	std::vector<SkIRect> areas; /* device pixels, apart from each other */
	SkIRect window;
	bool live = false; /* live content changed since the older frame */
	unsigned long epoch = 0; /* the buffer's: which nodes' notes about the older frame (AtlNode::shown) are about this buffer */
	unsigned long walk = 0;  /* this comparison */
	float light = 0; /* where the shadows' light is: over the middle of the window */
	bool fresh = false; /* everything is new: only the nodes' notes are taken */
	bool lost = false;  /* some could not be: none counts for the next frame */

	void add(SkRect d)
	{
		if (d.isEmpty())
			return;
		d.outset(DAMAGE_EDGE, DAMAGE_EDGE);
		if (d.intersect(SkRect::Make(window)))
			add(d.roundOut());
	}

	void add(const SkM44 &m, const SkRect &clip, const SkRect &b)
	{
		SkRect d = m.asM33().mapRect(b);
		if (!d.isFinite())
			d = clip;
		d.outset(DAMAGE_EDGE, DAMAGE_EDGE);
		if (!d.intersect(clip))
			return;
		SkIRect i = d.roundOut();
		if (i.intersect(window))
			add(i);
	}
	/* Areas that overlap or lie close become one: each is a walk through the tree, small gaps cost less than that. At
	 * most 6, then the two that waste least are joined. */
	void add(SkIRect r)
	{
		for (size_t i = 0; i < areas.size();) {
			if (SkIRect::Intersects(areas[i], r) || waste(areas[i], r) < 100000) {
				r.join(areas[i]);
				areas.erase(areas.begin() + i);
				i = 0;
			} else {
				i++;
			}
		}
		areas.push_back(r);
		if (areas.size() <= 6)
			return;
		size_t a = 0, b = 1;
		for (size_t i = 0; i < areas.size(); i++)
			for (size_t j = i + 1; j < areas.size(); j++)
				if (waste(areas[i], areas[j]) < waste(areas[a], areas[b]))
					a = i, b = j;
		r = areas[a];
		r.join(areas[b]);
		areas.erase(areas.begin() + b);
		areas.erase(areas.begin() + a);
		add(r);
	}
	static int64_t size(const SkIRect &r) { return (int64_t)r.width() * r.height(); }
	static int64_t waste(const SkIRect &a, const SkIRect &b)
	{
		SkIRect both = a;
		both.join(b);
		return size(both) - size(a) - size(b);
	}
	void add(const SkM44 &m, const SkRect &clip, P node)
	{
		GRect b;
		gsk.bounds(node, &b);
		add(m, clip, rect(&b));
	}
};

SkM44 transform_of(P node)
{
	alignas(16) unsigned char gm[64];
	float m[16];
	gsk.transform_to_matrix(gsk.tr_transform(node), gm);
	gsk.matrix_to_float(gm, m);
	return SkM44::ColMajor(m);
}

SkRect clip_of(const SkM44 &m, const SkRect &clip, const GRect *r)
{
	SkRect d = m.asM33().mapRect(rect(r));
	if (!d.isFinite())
		return clip;
	d.outset(1, 1);
	return d.intersect(clip) ? d : SkRect::MakeEmpty();
}

/* ---- the same inside views' recordings, whose render nodes change without their parents being recorded again (as
 * Android's HWUI does it, but down to single operations: an app whose whole screen is one view, Jetpack Compose, moves a
 * slider in the same recording as everything around it). Each node notes what the window shows of it. ---- */

SkRect rec_new(Damage &d, Recording *r, const SkMatrix &m, const SkRect &clip);
SkRect rec_diff(Damage &d, Recording *a, Recording *b, const SkMatrix &m, const SkRect &clip);

/* the area of the node's shadow, which no clip of its own cuts */
SkRect shadow_area(Damage &d, AtlNode *n, const SkMatrix &m, const SkRect &clip)
{
	SkPath ol;
	float dp = n->f[NP_DENSITY] > 0 ? n->f[NP_DENSITY] : 1;
	SkRect b;
	if (!(n->flags & NF_SHADOW) || !(n->f[NP_Z] > 0) || !n->outline(&ol) || ol.isEmpty())
		return SkRect::MakeEmpty();
	if (!SkShadowUtils::GetLocalBounds(m, ol, SkPoint3::Make(0, 0, n->f[NP_Z]), SkPoint3::Make(d.light, 0, 500 * dp),
	                                   800 * dp, SkShadowFlags::kTransparentOccluder_ShadowFlag, &b))
		return clip;
	return both(m.mapRect(b), clip);
}

SkRect node_clip(AtlNode *n, const SkMatrix &m, const SkRect &clip)
{
	SkRect c = n->cut();
	if (n->layer)
		c = both(c, SkRect::MakeWH(n->f[NP_W], n->f[NP_H]));
	return both(clip, m.mapRect(c).makeOutset(1, 1));
}

bool node_seen(Damage &d, AtlNode *n)
{
	if (n->walk == d.walk)
		return true;
	n->old = n->epoch == d.epoch ? n->dev : SkRect::Make(d.window);
	n->walk = d.walk;
	return false;
}

/* a node that was not there, or looks different: its area now */
SkRect node_new(Damage &d, AtlNode *n, SkMatrix m, const SkRect &clip)
{
	if (!node_seen(d, n))
		n->dev = SkRect::MakeEmpty();
	n->epoch = d.epoch;
	n->keep();
	if (!n->content || !(n->f[NP_ALPHA] > 0) || clip.isEmpty())
		return SkRect::MakeEmpty();
	m.preConcat(n->matrix());
	SkRect b = shadow_area(d, n, m, clip);
	b.join(rec_new(d, Recording::of(n->content.get()), m, node_clip(n, m, clip)));
	n->dev.join(b); /* drawn twice in a window: both places */
	return b;
}

/* a node in the same place of the same recording as in the last frame */
SkRect node_diff(Damage &d, AtlNode *n, const SkMatrix &m, const SkRect &clip)
{
	if (clip.isEmpty())
		return clip;
	bool known = n->epoch == d.epoch && n->walk != d.walk;
	if (!known || !n->same_props()) {
		SkRect b = node_new(d, n, m, clip);
		d.add(n->old);
		d.add(n->dev);
		return b;
	}
	node_seen(d, n);
	if (!n->content || !(n->f[NP_ALPHA] > 0)) {
		n->shown.content = n->content;
		return SkRect::MakeEmpty();
	}
	SkMatrix in = SkMatrix::Concat(m, n->matrix());
	SkRect b = shadow_area(d, n, in, clip);
	sk_sp<SkDrawable> last = n->shown.content;
	n->shown.content = n->content;
	b.join(rec_diff(d, Recording::of(last.get()), Recording::of(n->content.get()), in, node_clip(n, in, clip)));
	return n->dev = b;
}

SkRect kid_new(Damage &d, Recording *r, int i, const SkMatrix &m, const SkRect &clip)
{
	const Recording::Kid &k = r->kids[r->ops[i].kid];
	SkRect c = both(clip, m.mapRect(r->bounds[i]));
	AtlNode *n = AtlNode::of(k.d);
	/* a blur brings in what lies outside of its clip */
	SkRect b = n ? node_new(d, n, SkMatrix::Concat(m, k.m), k.filtered ? EVERYWHERE : c) : c;
	return k.filtered ? c : b;
}

SkRect kid_diff(Damage &d, Recording *r, int i, const SkMatrix &m, const SkRect &clip)
{
	const Recording::Kid &k = r->kids[r->ops[i].kid];
	SkRect c = both(clip, m.mapRect(r->bounds[i]));
	AtlNode *n = AtlNode::of(k.d);
	if (!n) { /* a video view's mark: it changes without notice */
		c = both(c, SkMatrix::Concat(m, k.m).mapRect(k.d->getBounds()));
		d.add(c);
		return c;
	}
	if (!k.filtered)
		return node_diff(d, n, SkMatrix::Concat(m, k.m), c);
	Damage in = d;
	in.areas.clear();
	in.window = EVERYWHERE.roundOut();
	node_diff(in, n, SkMatrix::Concat(m, k.m), EVERYWHERE);
	if (!in.areas.empty())
		d.add(c);
	return c;
}

SkRect rec_new(Damage &d, Recording *r, const SkMatrix &m, const SkRect &clip)
{
	SkRect b = both(m.mapRect(r->own), clip);
	for (int i = 0, n = r->kids.empty() ? 0 : (int)r->ops.size(); i < n; i++)
		if (r->ops[i].kid >= 0)
			b.join(kid_new(d, r, i, m, clip));
	return b;
}

SkRect rec_diff(Damage &d, Recording *a, Recording *b, const SkMatrix &m, const SkRect &clip)
{
	SkRect area = both(m.mapRect(b->own), clip);
	auto same = [&](int j) {
		if (b->ops[j].kid >= 0)
			area.join(kid_diff(d, b, j, m, clip));
	};
	int na = (int)a->ops.size(), nb = (int)b->ops.size(), head = 0, tail = 0;
	if (a == b) {
		if (!b->kids.empty())
			for (int j = 0; j < nb; j++)
				same(j);
		return area;
	}
	/* What draws the same in the same place in both needs nothing. Else both its old and its new area are drawn again;
	 * an operation that changes others (a clip, a move) has the area of all it changes. */
	while (head < na && head < nb && same_op(*a, head, *b, head))
		same(head++);
	while (tail < na - head && tail < nb - head && same_op(*a, na - 1 - tail, *b, nb - 1 - tail))
		same(nb - 1 - tail++);
	auto gone = [&](int i) {
		const Recording::Op &o = a->ops[i];
		AtlNode *n = o.kid >= 0 && !a->kids[o.kid].filtered ? AtlNode::of(a->kids[o.kid].d) : nullptr;
		if (n)
			d.add(n->walk == d.walk ? n->old : n->epoch == d.epoch ? n->dev : SkRect::Make(d.window));
		else
			d.add(both(m.mapRect(a->bounds[i]), clip));
	};
	auto come = [&](int j) {
		SkRect at = both(m.mapRect(b->bounds[j]), clip);
		if (b->ops[j].kid >= 0)
			area.join(at = kid_new(d, b, j, m, clip));
		d.add(at);
	};
	int i = head, j = head, ea = na - tail, eb = nb - tail;
	while (i < ea || j < eb) {
		if (i < ea && j < eb && same_op(*a, i, *b, j)) {
			i++;
			same(j++);
			continue;
		}
		/* one operation changed, or some came or went: up to 32, then two of the same again. Else all the rest is new. */
		int p = ea - i, q = eb - j;
		if (p && q && a->ops[i].type == b->ops[j].type)
			p = q = 1;
		else
			for (int k = 1; k <= 32 && p == ea - i && q == eb - j; k++)
				for (int x = 0; x <= k; x++)
					if (i + x + 1 < ea && j + k - x + 1 < eb && same_op(*a, i + x, *b, j + k - x) &&
					    same_op(*a, i + x + 1, *b, j + k - x + 1)) {
						p = x, q = k - x;
						break;
					}
		while (p--)
			gone(i++);
		while (q--)
			come(j++);
	}
	return area;
}

Recording *recording_of(P texture)
{
	return Recording::of((SkDrawable *)gsk.get_qdata(texture, gsk.q_pic));
}

/* the same node in both frames: only live content in it can have changed */
void damage_same(Damage &d, const SkM44 &m, const SkRect &clip, P n)
{
	if (!n || (!d.live && !d.fresh) || clip.isEmpty())
		return;
	switch (gsk.type(n)) {
	case N_CONTAINER:
		for (unsigned i = 0, c = gsk.cont_n(n); i < c; i++)
			damage_same(d, m, clip, gsk.cont_child(n, i));
		break;
	case N_TRANSFORM:
		damage_same(d, m * transform_of(n), clip, gsk.tr_child(n));
		break;
	case N_CLIP:
		damage_same(d, m, clip_of(m, clip, gsk.clip_clip(n)), gsk.clip_child(n));
		break;
	case N_ROUNDED_CLIP:
		damage_same(d, m, clip_of(m, clip, &gsk.rclip_clip(n)->bounds), gsk.rclip_child(n));
		break;
	case N_OPACITY:
		damage_same(d, m, clip, gsk.op_child(n));
		break;
	case N_DEBUG:
		damage_same(d, m, clip, gsk.debug_child(n));
		break;
	case N_SUBSURFACE:
		damage_same(d, m, clip, gsk.sub_child(n));
		break;
	case N_TEXTURE: {
		if (!gsk.get_qdata(gsk.tex(n), gsk.q_live))
			break;
		GRect r;
		gsk.bounds(n, &r);
		Recording *rec = recording_of(gsk.tex(n));
		if (rec && d.fresh)
			rec_new(d, rec, m.asM33(), clip_of(m, clip, &r));
		else if (rec)
			rec_diff(d, rec, rec, m.asM33(), clip_of(m, clip, &r));
		else if (d.fresh)
			d.lost = true;
		else
			d.add(m, clip, n);
		break;
	}
	case N_COLOR: case N_LINEAR: case N_REP_LINEAR: case N_RADIAL: case N_REP_RADIAL: case N_CONIC: case N_BORDER:
	case N_INSET: case N_OUTSET: case N_TEXT: case N_CAIRO: case N_TEXTURE_SCALE:
		break;
	default: /* effects: what is live in them is not looked for */
		if (d.fresh)
			d.lost = true;
		else
			d.add(m, clip, n);
	}
}

/* a node that is new in the window */
void damage_new(Damage &d, const SkM44 &m, const SkRect &clip, P n)
{
	d.add(m, clip, n);
	d.fresh = true;
	damage_same(d, m, clip, n);
	d.fresh = false;
}

void damage(Damage &d, const SkM44 &m, const SkRect &clip, P a, P b)
{
	if (a == b) {
		damage_same(d, m, clip, a);
		return;
	}
	if (clip.isEmpty())
		return;
	int type = b ? gsk.type(b) : 0;
	if (a && b && gsk.type(a) == type) {
		switch (type) {
		case N_CONTAINER: {
			unsigned na = gsk.cont_n(a), nb = gsk.cont_n(b), head = 0, tail = 0;
			if (na == nb) {
				for (unsigned i = 0; i < nb; i++)
					damage(d, m, clip, gsk.cont_child(a, i), gsk.cont_child(b, i));
				return;
			}
			while (head < na && head < nb && gsk.cont_child(a, head) == gsk.cont_child(b, head))
				damage_same(d, m, clip, gsk.cont_child(b, head++));
			while (tail < na - head && tail < nb - head &&
			       gsk.cont_child(a, na - 1 - tail) == gsk.cont_child(b, nb - 1 - tail))
				damage_same(d, m, clip, gsk.cont_child(b, nb - 1 - tail++));
			for (unsigned i = head; i < na - tail; i++)
				d.add(m, clip, gsk.cont_child(a, i));
			for (unsigned i = head; i < nb - tail; i++)
				damage_new(d, m, clip, gsk.cont_child(b, i));
			return;
		}
		case N_TRANSFORM: {
			SkM44 ta = transform_of(a), tb = transform_of(b);
			if (ta != tb)
				break;
			damage(d, m * tb, clip, gsk.tr_child(a), gsk.tr_child(b));
			return;
		}
		case N_CLIP: {
			const GRect *ca = gsk.clip_clip(a), *cb = gsk.clip_clip(b);
			if (memcmp(ca, cb, sizeof *ca))
				break;
			damage(d, m, clip_of(m, clip, cb), gsk.clip_child(a), gsk.clip_child(b));
			return;
		}
		case N_ROUNDED_CLIP: {
			const GRRect *ca = gsk.rclip_clip(a), *cb = gsk.rclip_clip(b);
			if (memcmp(ca, cb, sizeof *ca))
				break;
			damage(d, m, clip_of(m, clip, &cb->bounds), gsk.rclip_child(a), gsk.rclip_child(b));
			return;
		}
		case N_OPACITY:
			if (gsk.op_opacity(a) != gsk.op_opacity(b))
				break;
			damage(d, m, clip, gsk.op_child(a), gsk.op_child(b));
			return;
		case N_DEBUG:
			damage(d, m, clip, gsk.debug_child(a), gsk.debug_child(b));
			return;
		case N_SUBSURFACE:
			damage(d, m, clip, gsk.sub_child(a), gsk.sub_child(b));
			return;
		case N_COLOR: {
			GRect ra, rb;
			gsk.bounds(a, &ra);
			gsk.bounds(b, &rb);
			if (!memcmp(&ra, &rb, sizeof ra) && col(gsk.color(a)) == col(gsk.color(b)))
				return;
			break;
		}
		case N_TEXTURE: {
			GRect ra, rb;
			gsk.bounds(a, &ra);
			gsk.bounds(b, &rb);
			if (memcmp(&ra, &rb, sizeof ra))
				break;
			if (gsk.tex(a) != gsk.tex(b)) {
				Recording *pa = recording_of(gsk.tex(a)), *pb = recording_of(gsk.tex(b));
				if (!pa || !pb)
					break;
				rec_diff(d, pa, pb, m.asM33(), clip_of(m, clip, &rb));
				return;
			}
			damage_same(d, m, clip, b);
			return;
		}
		}
	}
	if (a)
		d.add(m, clip, a);
	if (b)
		damage_new(d, m, clip, b);
}

/* ---- the window's surface ---- */

bool g_root_alpha = getenv("ATL_SKIA_ROOT_ALPHA") != nullptr; /* test: always hand the window with alpha */
long g_last_gpu = 0; /* GPUTotal at the end of the last frame (memory probe) */
int g_root_state = 0;   /* 0 not decided, 1 on, -1 off */
bool g_root_stats = false;

#ifdef ATL_SKIA_GPU
/* a GL texture of a window's size, drawn into while GTK does not hold it */
struct RootBuf {
	sk_sp<SkSurface> surface;
	int w, h;
	int busy; /* textures of it that GTK holds */
	unsigned long used; /* frame it was last drawn in */
	const void *owner = nullptr; /* the view it shows (atlskia_root_owner); none once that left the screen */
	/* what its pixels show: the window's node (a reference) and the state of live content then; no node: all is drawn */
	P shown = nullptr;
	unsigned long live = 0;
	unsigned long epoch = 0; /* the nodes' notes (AtlNode::shown) with this number are about its pixels */
	/* the texture GTK got of it last (a reference) and its format: the next one tells GTK where it differs, so GTK and
	 * the compositor redraw no more than that either. Only with one buffer: with more, each has frames of its own. */
	P tex = nullptr;
	int format = 0;

	void handed(P texture, int fmt)
	{
		if (texture)
			gtk.object_ref(texture);
		P old = tex;
		tex = texture;
		format = fmt;
		if (old)
			gtk.object_unref(old);
	}
	void show(P node, unsigned long gen)
	{
		if (node)
			gsk.node_ref(node);
		if (shown)
			gsk.node_unref(shown);
		shown = node;
		live = gen;
	}
	~RootBuf() { show(nullptr, 0); }
};
std::vector<RootBuf *> g_rootbufs;
/* one texture handed to GTK: its buffer and the fence of the frame drawn into it. The fence goes when GTK gives that
 * texture back. (They used to go only once GTK held no texture of the buffer at all, which with one buffer and an app
 * that keeps drawing never happens: a React Native app's spinner piled up fences, and with them what the PowerVR driver keeps
 * for each fenced frame, 11-12 MB every few frames, until the TV was out of GPU memory.) */
struct RootTex {
	RootBuf *buf;
	void *sync;
};
std::vector<RootTex *> g_root_back; /* given back by GTK (inside its render, its context current) */
long g_root_fences = 0; /* fences of textures GTK still holds */

void root_buf_released(void *p) { g_root_back.push_back((RootTex *)p); }

void root_bufs_back()
{
	for (RootTex *t : g_root_back) {
		if (t->buf->busy > 0)
			t->buf->busy--;
		if (t->sync) {
			g_gpu.DeleteSync(t->sync);
			g_root_fences--;
		}
		delete t;
	}
	g_root_back.clear();
}

/* the view drawn next: an activity and a dialog over it can have the same size, and each needs a buffer of its own */
const void *g_root_owner = nullptr;

/* One buffer per window, drawn into while GTK still holds its last frame: the default when Skia draws in GTK's GL
 * context, where GL runs Skia's drawing and GTK's in the order they were given, so GTK has finished with a frame
 * before the next is drawn into the same buffer (on the TV's PowerVR a second 1080p buffer cost 17 MB: 8 MB of
 * texture and as much again in the driver). GTK only samples it again if it redraws the window without a new frame,
 * which then shows the new one. ATL_SKIA_ROOT_BUFFERS=1: always one; =2: two (GTK's last frame never drawn into). */
bool root_one_buffer()
{
	static const char *nb = getenv("ATL_SKIA_ROOT_BUFFERS");
	static const bool one = nb ? !strcmp(nb, "1") : g_gpu.shared_gtk;
	return one;
}

/* the owner's buffer of w x h, one of that size that no view needs any more, or a new one. Several windows (an activity and
 * its popup) each keep theirs. Buffers of a view that left the screen are freed, others of another size or view (a resized
 * window) once they went unused for 30 frames. */
RootBuf *root_buf(const void *owner, int w, int h)
{
	auto own = [&](RootBuf *b) { return b->owner == owner && b->w == w && b->h == h; };
	auto gone = [&](RootBuf *b) { return owner && !b->owner; };
	auto unused = [&](RootBuf *b) { return !own(b) && (gone(b) || g_root_frame - b->used > 30); };
	for (RootBuf *b : g_rootbufs)
		if (unused(b))
			b->handed(nullptr, 0);
	root_bufs_back();
	RootBuf *pick = nullptr;
	for (RootBuf *b : g_rootbufs)
		if (own(b) && (!b->busy || root_one_buffer()) && (!pick || (pick->busy && !b->busy)))
			pick = b;
	size_t busy = 0;
	for (auto it = g_rootbufs.begin(); it != g_rootbufs.end();) {
		RootBuf *b = *it;
		if (!pick && b->w == w && b->h == h && (!b->busy || (root_one_buffer() && gone(b)))) {
			pick = b;
			b->show(nullptr, 0); /* another view's picture */
			b->handed(nullptr, 0);
		} else if (b->busy) {
			busy++;
		} else if (unused(b)) {
			delete b;
			it = g_rootbufs.erase(it);
			continue;
		}
		++it;
	}
	if (!pick) {
		sk_sp<SkSurface> s = SkSurfaces::RenderTarget(g_gpu.gr.get(), skgpu::Budgeted::kNo,
		                                              SkImageInfo::Make(w, h, kRGBA_8888_SkColorType, kPremul_SkAlphaType),
		                                              0, kTopLeft_GrSurfaceOrigin, nullptr);
		if (!s)
			return nullptr;
		pick = new RootBuf{s, w, h, 0, 0};
		g_rootbufs.push_back(pick);
		if (busy >= 3)
			fprintf(stderr, "atlskia: window buffers: %zu, GTK holds %zu\n", g_rootbufs.size(), busy);
	}
	pick->used = g_root_frame;
	pick->owner = owner;
	return pick;
}

/* memory low: buffers GTK does not hold are freed, but the one the next frame needs */
/* After 2 s without a frame the scratch textures of layers go, after 30 s (a still window: most of a TV app's time) all of
 * Skia's GPU cache: atlases of glyphs and paths, images (each kept texture also costing the PowerVR driver memory of its
 * own). Before 30 s someone is likely still choosing: the next key press would have to build it all again, in the first
 * frame of its animation. The window's buffer stays. ATL_SKIA_IDLE_FREE=0: all is kept. */
double g_root_last_ms = 0;
bool g_idle_free_on = !(getenv("ATL_SKIA_IDLE_FREE") && !strcmp(getenv("ATL_SKIA_IDLE_FREE"), "0"));
unsigned g_idle_free_src = 0;
int idle_free(void *)
{
	static double scratch_gone = 0; /* the last frame before which they went */
	double still = now_ms() - g_root_last_ms;
	if (still < 2000 || (still < 30000 && scratch_gone == g_root_last_ms))
		return 1;
	scratch_gone = g_root_last_ms;
	bool all = still >= 30000;
	if (all)
		g_idle_free_src = 0;
	/* Expire previous frames even when the compositor stopped asking for snapshots. */
	for (auto it = g_cairo_images.begin(); it != g_cairo_images.end();) {
		if (it->second.frame != g_root_frame)
			it = g_cairo_images.erase(it);
		else
			++it;
	}
	if (g_gpu.state != 1 || !g_gpu.gr)
		return !all;
	gpu_current();
	size_t bytes = 0, left = 0;
	g_gpu.gr->getResourceCacheUsage(nullptr, &bytes);
	long g0 = g_root_stats ? meminfo_mb("GPUTotal") : 0;
	if (all)
		g_gpu.gr->freeGpuResources();
	else
		g_gpu.gr->purgeUnlockedResources(GrPurgeResourceOptions::kScratchResourcesOnly);
	g_gpu.gr->getResourceCacheUsage(nullptr, &left);
	g_gpu.Flush();
	gpu_done();
	if (g_root_stats)
		fprintf(stderr, "atlskia: window still: GPU cache %zu -> %zu KB, GPUTotal %ld -> %ld MB\n", bytes >> 10, left >> 10, g0,
		        meminfo_mb("GPUTotal"));
	return !all;
}

void idle_free_arm()
{
	g_root_last_ms = now_ms();
	if (!g_idle_free_on || g_idle_free_src)
		return;
	static unsigned (*timeout_add)(unsigned, int (*)(void *), void *) =
	    (unsigned (*)(unsigned, int (*)(void *), void *))dlsym(RTLD_DEFAULT, "g_timeout_add");
	if (timeout_add)
		g_idle_free_src = timeout_add(1000, idle_free, nullptr);
}

void root_trim()
{
	if (g_gpu.state != 1)
		return;
	gpu_current();
	root_bufs_back();
	for (RootBuf *b : g_rootbufs) {
		b->show(nullptr, 0);
		b->handed(nullptr, 0);
	}
	root_bufs_back();
	bool kept = false;
	for (auto it = g_rootbufs.begin(); it != g_rootbufs.end();) {
		RootBuf *b = *it;
		if (!b->busy && kept) {
			delete b;
			it = g_rootbufs.erase(it);
			continue;
		}
		if (!b->busy)
			kept = true;
		++it;
	}
}
#else
void root_trim() {}
#endif

void append_holes(Frame &f, void *snapshot)
{
	if (f.holes.empty() || !gsk.composite_node_new)
		return;
	static const GRGBA clear = {0, 0, 0, 0}, white = {1, 1, 1, 1};
	for (const SkIRect &h : f.holes) {
		GRect r = {h.fLeft / (float)f.scale, h.fTop / (float)f.scale, h.width() / (float)f.scale, h.height() / (float)f.scale};
		P hole = gsk.color_node_new(&clear, &r);
		P mask = gsk.color_node_new(&white, &r);
		P node = gsk.composite_node_new(hole, mask, 11 /* GSK_PORTER_DUFF_CLEAR */);
		gsk.append_node(snapshot, node);
		gsk.node_unref(node);
		gsk.node_unref(mask);
		gsk.node_unref(hole);
	}
}

bool root_enabled()
{
	if (g_root_state)
		return g_root_state > 0;
	const char *e = getenv("ATL_SKIA_ROOT");
	if (e && !strcmp(e, "0")) {
		g_root_state = -1;
		return false;
	}
	pthread_once(&g_skia_once, skia_init);
	if (!gsk_ready()) {
		g_root_state = -1;
		fprintf(stderr, "atlskia: whole-window drawing off (GTK functions missing): views draw one by one\n");
		return false;
	}
	g_root_stats = getenv("ATL_SKIA_ROOT_STATS") != nullptr;
	g_root_state = 1;
	return true;
}

#ifdef ATL_SKIA_GPU
/* everything Skia's GPU context holds, budgeted or not, summed by kind (the memory probe of the 5th frame) */
struct GpuDump : public SkTraceMemoryDump {
	std::map<std::string, std::pair<uint64_t, uint64_t>> kinds; /* kind -> (bytes, budgeted bytes) */
	std::map<std::string, bool> budgeted;
	std::map<std::string, std::string> kind_of;
	std::string big; /* each resource of 256 KB or more */
	void dumpNumericValue(const char *name, const char *value, const char *, uint64_t v) override
	{
		if (strcmp(value, "size"))
			return;
		std::string n = name, k = n;
		/* skia/gr_texture_0x.., skia/gr_buffer_.., skia/sk_glyph_cache: the kind is the part before the id */
		size_t sl = k.rfind('/');
		std::string leaf = sl == std::string::npos ? k : k.substr(sl + 1);
		size_t us = leaf.find("_0x");
		if (us == std::string::npos)
			us = leaf.find_last_of("_");
		if (us != std::string::npos && us > 0)
			leaf = leaf.substr(0, us);
		kind_of[n] = leaf;
		kinds[leaf].first += v;
		if (v >= (256u << 10))
			big += " " + n.substr(n.rfind('/') + 1) + "=" + std::to_string(v >> 10) + "K";
	}
	void dumpBudgetedState(const char *name, bool b) override
	{
		if (b && kind_of.count(name))
			budgeted[name] = true;
	}
	void setMemoryBacking(const char *, const char *, const char *) override {}
	void setDiscardableMemoryBacking(const char *, const SkDiscardableMemory &) override {}
	LevelOfDetail getRequestedDetails() const override { return SkTraceMemoryDump::kObjectsBreakdowns_LevelOfDetail; }
};

void gpu_dump()
{
	GpuDump d;
	g_gpu.gr->dumpMemoryStatistics(&d);
	std::string out;
	uint64_t total = 0;
	for (auto &kv : d.kinds) {
		char b[96];
		snprintf(b, sizeof b, " %s %llu KB;", kv.first.c_str(), (unsigned long long)(kv.second.first >> 10));
		out += b;
		total += kv.second.first;
	}
	fprintf(stderr, "atlskia: Skia GPU memory %llu KB:%s large:%s\n", (unsigned long long)(total >> 10), out.c_str(), d.big.c_str());
}
#endif

/* the open holes of video views drawn into recordings under the window being drawn (x, y, w, h in its coordinates),
 * handed over by ATL just before atlskia_root_render (see VideoMark in atlskia.cpp) */
std::vector<SkIRect> g_root_video_holes;
std::vector<SkIRect> g_root_hole_areas; /* the same in pixels, while the window is drawn */

bool over_video_hole(const SkIRect &dev)
{
	for (const SkIRect &h : g_root_hole_areas)
		if (SkIRect::Intersects(h, dev))
			return true;
	return false;
}

EXPORT void atlskia_root_video_holes(const int *xywh, int n)
{
	g_root_video_holes.clear();
	for (int i = 0; xywh && i < n; i++)
		g_root_video_holes.push_back(SkIRect::MakeXYWH(xywh[4 * i], xywh[4 * i + 1], xywh[4 * i + 2], xywh[4 * i + 3]));
}

#ifdef ATL_SKIA_GPU
/* ATL_SKIA_ROOT_PARTIAL=0: every frame is drawn whole; =1: only Skia's part of it is partial, GTK draws the window whole */
int g_root_partial = getenv("ATL_SKIA_ROOT_PARTIAL") ? atoi(getenv("ATL_SKIA_ROOT_PARTIAL")) : 2;
/* test: after a partial frame the window is drawn whole beside it, and the pixels are compared */
bool g_root_check = getenv("ATL_SKIA_ROOT_CHECK") != nullptr;

void root_check(SkSurface *shown, P node, int scale, const std::vector<SkIRect> &areas)
{
	static unsigned long frames = 0, bad = 0;
	SkImageInfo info = shown->imageInfo();
	sk_sp<SkSurface> s = SkSurfaces::RenderTarget(g_gpu.gr.get(), skgpu::Budgeted::kYes, info, 0, kTopLeft_GrSurfaceOrigin, nullptr);
	if (!s)
		return;
	Frame f;
	f.scale = scale;
	f.k = s->getCanvas();
	f.k->clear(SK_ColorTRANSPARENT);
	f.k->scale(scale, scale);
	draw_node(f, node);
	int w = info.width(), h = info.height(), most = 0;
	std::vector<uint8_t> a((size_t)w * h * 4), b(a.size());
	if (!shown->readPixels(info, a.data(), w * 4, 0, 0) || !s->readPixels(info, b.data(), w * 4, 0, 0))
		return;
	SkIRect at = SkIRect::MakeEmpty();
	unsigned long n = 0, missed = 0; /* missed: outside of what was drawn again */
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			int worst = 0;
			for (int c = 0; c < 4; c++)
				worst = std::max(worst, std::abs(a[((size_t)y * w + x) * 4 + c] - b[((size_t)y * w + x) * 4 + c]));
			most = std::max(most, worst);
			if (worst > 3) {
				n++;
				missed += std::none_of(areas.begin(), areas.end(), [&](const SkIRect &r) { return r.contains(x, y); });
				at.join(SkIRect::MakeXYWH(x, y, 1, 1));
			}
		}
	frames++;
	if (n)
		bad++;
	if (n || frames % 20 == 0)
		fprintf(stderr, "atlskia: check: frame %lu, %zu areas: %lu pixels differ (at most %d, %lu outside) in %d,%d %dx%d; %lu of %lu frames differ\n",
		        g_root_frame, areas.size(), n, most, missed, at.fLeft, at.fTop, at.width(), at.height(), bad, frames);
}
#endif

bool root_draw(void *node, void *snapshot, int w, int h, int scale)
{
	double t0 = now_ms();
	g_root_frame++;
	/* ATL_SKIA_ROOT_DUMP=<file>: the window's render nodes of the last frame in GTK's text format (for finding what
	 * draws differently from GTK) */
	static const char *dump = getenv("ATL_SKIA_ROOT_DUMP");
	if (dump) {
		int (*write)(P, const char *, P *) = (int (*)(P, const char *, P *))dlsym(RTLD_DEFAULT, "gsk_render_node_write_to_file");
		if (write)
			write(node, dump, nullptr);
	}
	int pw = w * scale, ph = h * scale;
	std::vector<SkIRect> areas = {SkIRect::MakeWH(pw, ph)}; /* what is drawn */
	Frame f;
	f.scale = scale;
	/* video views in recordings: their marks clear the pixels while the window is drawn, these keep its alpha */
	for (const SkIRect &v : g_root_video_holes) {
		SkIRect dev = SkIRect::MakeLTRB(v.fLeft * scale, v.fTop * scale, v.fRight * scale, v.fBottom * scale);
		if (dev.intersect(SkIRect::MakeWH(w * scale, h * scale)))
			f.holes.push_back(dev);
	}
	g_root_video_holes.clear();
	g_root_hole_areas = f.holes;
	GRect at = {0, 0, (float)w, (float)h};
	bool done = false;
#ifdef ATL_SKIA_GPU
	if (gpu_ready()) {
		gpu_current();
		bool probe = g_root_stats; /* diagnostic GL flush and memory dumps only on request */
		long g0 = probe ? meminfo_mb("GPUTotal") : 0;
		RootBuf *rb = root_buf(g_root_owner, pw, ph);
		long g1 = probe ? meminfo_mb("GPUTotal") : 0;
		if (rb) {
			/* the buffer still has the window's last frame: only what changed since is drawn again. A window with a
			 * video hole is drawn whole, since drawing it finds the holes. */
			unsigned long gen = g_live_gen;
			static unsigned long epochs = 0;
			bool noted = false; /* the nodes in the window know what the buffer shows of them now */
			if (g_root_partial && rb->shown && f.holes.empty()) {
				Damage d;
				d.epoch = rb->epoch;
				d.walk = g_root_frame;
				d.light = pw / 2.0f;
				d.window = areas[0];
				d.live = g_live_video || gen != rb->live;
				damage(d, SkM44::Scale(scale, scale), SkRect::Make(d.window), rb->shown, node);
				f.partial = d.areas.size() != 1 || d.areas[0] != d.window;
				areas = d.areas;
				noted = !d.lost;
			}
			if (!noted)
				rb->epoch = ++epochs;
			if (f.partial && areas.empty() && rb->tex) { /* asked for, but nothing looks different: the last frame again */
				rb->show(node, gen);
				if (g_root_check)
					root_check(rb->surface.get(), node, scale, areas);
				gtk.snapshot_append_texture(snapshot, rb->tex, &at);
				done = true;
			}
		}
		if (rb && !done) {
			g_cull = f.partial ? rb->epoch : 0;
			f.k = rb->surface->getCanvas();
			for (const SkIRect &area : areas) {
				f.k->save();
				if (f.partial)
					f.k->clipIRect(area);
				f.k->clear(SK_ColorTRANSPARENT);
				f.k->scale(scale, scale);
				draw_node(f, node);
				f.k->restore();
			}
			g_cull = 0;
			g_gpu.gr->flushAndSubmit(rb->surface.get(), GrSyncCpu::kNo);
			rb->show(f.holes.empty() ? node : nullptr, g_live_gen);
			if (f.partial && g_root_check)
				root_check(rb->surface.get(), node, scale, areas);
			if (probe) {
				g_gpu.Flush();
				fprintf(stderr, "atlskia: frame %lu GPU memory: %ld MB at the start (%+ld since the last frame), %+ld for the "
				        "buffer, %+ld drawing\n", g_root_frame, g0, g_last_gpu ? g0 - g_last_gpu : 0, g1 - g0,
				        meminfo_mb("GPUTotal") - g1);
				g_last_gpu = meminfo_mb("GPUTotal");
				if (g_root_frame <= 2 || g_root_frame == 5)
					gpu_dump();
			}
			GrBackendTexture bt = SkSurfaces::GetBackendTexture(rb->surface.get(), SkSurfaces::BackendHandleAccess::kFlushRead);
			GrGLTextureInfo ti;
			if (bt.isValid() && GrBackendTextures::GetGLTextureInfo(bt, &ti)) {
				RootTex *rt = new RootTex{rb, g_gpu.FenceSync(0x9117 /* GL_SYNC_GPU_COMMANDS_COMPLETE */, 0)};
				g_gpu.Flush();
				void *bld = g_gpu.builder_new();
				g_gpu.b_context(bld, g_gpu.glctx);
				g_gpu.b_id(bld, ti.fID);
				g_gpu.b_width(bld, pw);
				g_gpu.b_height(bld, ph);
				/* a window whose content covers it opaquely (most) goes to GTK as an opaque texture: GTK then knows the
				 * window is opaque (occlusion, no blending of the whole window) */
				GRect op;
				bool opaque = f.holes.empty() && gsk.opaque_rect && gsk.opaque_rect(node, &op) && op.x <= 0 && op.y <= 0 &&
				              op.x + op.w >= w && op.y + op.h >= h && !g_root_alpha;
				int format = opaque ? 31 /* GDK_MEMORY_R8G8B8X8 */ : 2 /* GDK_MEMORY_R8G8B8A8_PREMULTIPLIED */;
				g_gpu.b_format(bld, format);
				bool tell = root_one_buffer() && g_root_partial > 1 && g_gpu.b_update_texture && g_gpu.b_update_region &&
				            g_gpu.region_new && g_gpu.region_free;
				if (tell && f.partial && rb->tex && rb->format == format) {
					std::vector<int> r;
					for (const SkIRect &a : areas)
						r.insert(r.end(), {a.fLeft, a.fTop, a.width(), a.height()});
					void *region = g_gpu.region_new(r.data(), (int)areas.size());
					g_gpu.b_update_texture(bld, rb->tex);
					g_gpu.b_update_region(bld, region);
					g_gpu.region_free(region);
				}
				if (g_root_frame <= 2)
					fprintf(stderr, "atlskia: window texture %s\n", opaque ? "opaque (RGBX)" : "with alpha");
				if (rt->sync)
					g_gpu.b_sync(bld, rt->sync);
				void *tex = g_gpu.b_build(bld, root_buf_released, rt);
				gtk.object_unref(bld);
				if (tex) {
					rb->busy++;
					if (rt->sync)
						g_root_fences++;
					if (tell)
						rb->handed(tex, format);
					append_holes(f, snapshot);
					gtk.snapshot_append_texture(snapshot, tex, &at);
					gtk.object_unref(tex);
					done = true;
				} else {
					if (rt->sync)
						g_gpu.DeleteSync(rt->sync);
					delete rt;
				}
			}
			if (!done)
				rb->handed(nullptr, 0); /* GTK did not get this frame: the next one's area does not start from its last */
		}
		gpu_done();
		idle_free_arm();
	}
#endif
	if (!done) {
		tune_malloc_once();
		size_t stride = (size_t)pw * 4;
		TexBuf *tb = new TexBuf(texbuf_acquire(stride * ph));
		if (!tb->data) {
			delete tb;
			return false;
		}
		sk_sp<SkSurface> s = SkSurfaces::WrapPixels(SkImageInfo::MakeN32Premul(pw, ph), tb->data, stride);
		if (!s) {
			texbuf_release(tb);
			return false;
		}
		f.k = s->getCanvas();
		f.k->clear(SK_ColorTRANSPARENT);
		f.k->scale(scale, scale);
		draw_node(f, node);
		s.reset();
		void *bytes = gtk.bytes_new_with_free_func(tb->data, stride * ph, texbuf_release, tb);
		void *tex = gtk.memory_texture_new(pw, ph, G_MEMORY_B8G8R8A8_PREMULTIPLIED, bytes, stride);
		gtk.bytes_unref(bytes);
		append_holes(f, snapshot);
		gtk.snapshot_append_texture(snapshot, tex, &at);
		gtk.object_unref(tex);
	}
	cairo_images_age();
	/* Keep the first-frame timing marker. Full counters are opt-in. */
	if (!g_root_stats && g_root_frame == 1)
		fprintf(stderr, "atlskia: window %dx%d frame 1 drawn by Skia%s: %.1f ms\n", pw, ph, done ? " on the GPU" : "", now_ms() - t0);
	if (g_root_stats) {
		int bufs = 0, held = 0, cache_n = 0;
		int64_t drawn = 0;
		for (const SkIRect &a : areas)
			drawn += Damage::size(a);
		long fences = 0;
		size_t cache_b = 0;
#ifdef ATL_SKIA_GPU
		bufs = (int)g_rootbufs.size();
		fences = g_root_fences;
		for (RootBuf *b : g_rootbufs)
			held += b->busy;
		if (g_gpu.state == 1)
			g_gpu.gr->getResourceCacheUsage(&cache_n, &cache_b);
#endif
#ifdef ATL_SKIA_GPU
		if (g_disk_cache && g_root_frame == 5)
			fprintf(stderr, "atlskia: GPU programs: %u from the disk cache, %u stored (%s)\n", g_disk_cache->loaded,
			        g_disk_cache->stored, g_disk_cache->dir.c_str());
#endif
		fprintf(stderr, "atlskia: window %dx%d frame %lu drawn by Skia%s: %u nodes, %u view pictures, %u not drawable, %zu holes, %.1f %% of it in %zu areas, "
		        "%.1f ms; buffers %d (GTK holds %d, fences %ld), GPU cache %d items %zu KB, images %zu KB, GPUTotal %ld MB\n",
		        pw, ph, g_root_frame, done ? " on the GPU" : "", f.nodes, f.pictures, f.unknown, f.holes.size(),
		        100.0 * drawn / ((double)pw * ph), areas.size(),
		        now_ms() - t0, bufs, held, fences, cache_n, cache_b >> 10, g_image_bytes >> 10, meminfo_mb("GPUTotal"));
	}
	return true;
}

} /* namespace */

/* called by WrapperWidget.c (libtranslation_layer_main.so) through dlopen("libatlskia.so", RTLD_NOLOAD) */
EXPORT int atlskia_root_begin(void)
{
	if (!root_enabled())
		return 0;
	g_root_depth++;
	return 1;
}

EXPORT void atlskia_root_end(void)
{
	if (g_root_depth > 0)
		g_root_depth--;
}

/* the view whose render node atlskia_root_render gets next */
EXPORT void atlskia_root_owner(const void *view)
{
#ifdef ATL_SKIA_GPU
	g_root_owner = view;
#endif
}

/* a view left the screen: the next one can have its buffer */
EXPORT void atlskia_root_gone(const void *view)
{
#ifdef ATL_SKIA_GPU
	for (RootBuf *b : g_rootbufs)
		if (b->owner == view)
			b->owner = nullptr;
#endif
}

/* the window's render node drawn by Skia into `snapshot` as one texture (1); 0 if it could not be (the caller appends
 * the node as it is) */
EXPORT int atlskia_root_render(void *node, void *snapshot, int w, int h, int scale)
{
	if (!node || !snapshot || w <= 0 || h <= 0 || g_root_state != 1)
		return 0;
	if (scale < 1)
		scale = 1;
	if ((int64_t)w * scale * h * scale > MAX_VIEW_PIXELS)
		return 0;
	return root_draw(node, snapshot, w, h, scale) ? 1 : 0;
}

/* render nodes drawn by Skia into a new GdkMemoryTexture of w x h (one reference), for a Bitmap that views were drawn
 * into (android.graphics.Bitmap's canvas): their nodes hold pictures only Skia can draw. 0 when it cannot be done here
 * (the caller renders the node with GSK). Main thread only: the caches above are not shared between threads. */
EXPORT void *atlskia_render_texture(void *node, int w, int h)
{
	if (!node || w <= 0 || h <= 0 || g_root_state != 1 || (int64_t)w * h > MAX_VIEW_PIXELS)
		return nullptr;
	size_t stride = (size_t)w * 4;
	uint8_t *px = (uint8_t *)calloc(1, stride * h);
	if (!px)
		return nullptr;
	sk_sp<SkSurface> s = SkSurfaces::WrapPixels(SkImageInfo::MakeN32Premul(w, h), px, stride);
	if (!s) {
		free(px);
		return nullptr;
	}
	Frame f;
	f.k = s->getCanvas();
	f.scale = 1;
	draw_node(f, node);
	s.reset();
	void *bytes = gtk.bytes_new_with_free_func(px, stride * h, free, px);
	void *tex = gtk.memory_texture_new(w, h, G_MEMORY_B8G8R8A8_PREMULTIPLIED, bytes, stride);
	gtk.bytes_unref(bytes);
	return tex;
}

namespace {
