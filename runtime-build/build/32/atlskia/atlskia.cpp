/*
 * libatlskia.so - a Skia (CPU raster) Canvas for Android Translation Layer's on-screen views.
 *
 * Android's Canvas is Skia. ATL's own Canvas (android.atl.GskCanvas) translates each call into GTK/GSK render nodes, which
 * has no equivalent of many Android operations: blend modes, color filters, layers (saveLayer), clip paths in the
 * middle of a draw, gradients along paths, drawPoints, drawColor(mode)... Apps that use them show wrong colors or miss
 * parts of their interface. This library draws a view's Canvas calls with the real Skia into a pixel buffer and hands
 * the pixels to the toolkit as one texture (android.atl.SkiaCanvas, switched on per app with ATL_SKIA=1).
 *
 * Layout of this file:
 *   1. the Skia canvas: scratch buffer pool, paint conversion, every draw operation. No toolkit code.
 *   2. the toolkit bridge (GTK 4): GskPath -> SkPath, GdkTexture -> SkImage, pixels -> GdkMemoryTexture appended
 *      to a GtkSnapshot. GLib/GDK/GSK/GTK functions are resolved with dlsym() from the process, like libatlbmpfix.so,
 *      so this library has no DT_NEEDED on them. This is the only part a different toolkit (SDL2) has to replace.
 *   3. the JNI entry points of android.atl.SkiaCanvas (RegisterNatives from JNI_OnLoad).
 *
 * Built by runtime-build/build/32/atlskia/build32.sh (stage skia of build-in-container.sh): Skia is linked statically with hidden symbols.
 */
#define SK_RELEASE /* as the library is built: Skia's own structures (src/core) differ in a debug build */
#include <dlfcn.h>
#include <sys/stat.h>
#include <jni.h>
#include <malloc.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <list>
#include <map>
#include <cmath>
#include <memory>
#include <string>
#include <unordered_map>
#include <optional>
#include <vector>

#include "include/core/SkBitmap.h"
#include "include/core/SkBlendMode.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkData.h"
#include "include/core/SkDrawable.h"
#include "include/core/SkFont.h"
#include "include/core/SkFontArguments.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkGraphics.h"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkBlurTypes.h"
#include "include/core/SkPathUtils.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkPoint3.h"
#include "include/core/SkRRect.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTextBlob.h"
#include "include/core/SkTraceMemoryDump.h"
#include "include/effects/SkDashPathEffect.h"
#include "include/effects/SkGradient.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkLumaColorFilter.h"
#include "include/ports/SkFontMgr_fontconfig.h"
#include "include/ports/SkFontScanner_FreeType.h"
#include "include/utils/SkShadowUtils.h"
#include "src/core/SkRecord.h"
#include "src/core/SkRecordCanvas.h"
#include "src/core/SkRecordDraw.h"
#include "src/core/SkRecordedDrawable.h"
#include "src/core/SkRecords.h"
#include "src/core/SkTextBlobPriv.h"
#include "src/shaders/SkLocalMatrixShader.h"
#include "src/shaders/SkShaderBase.h"
#ifdef ATL_SKIA_GPU
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLAssembleInterface.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLDirectContext.h"
#include "include/gpu/ganesh/gl/GrGLInterface.h"
#include "include/gpu/ganesh/gl/GrGLTypes.h"
#endif

#define EXPORT extern "C" __attribute__((visibility("default")))

/* ====================================================================================================================
 * 2. toolkit bridge (GTK 4). Types are declared here so no GTK headers are needed to build the library.
 * ==================================================================================================================== */
namespace {

struct GRect { float x, y, w, h; };
struct GPoint { float x, y; };
typedef void *gpointer;
typedef int gboolean;
typedef unsigned long gsize;

enum { G_PATH_MOVE = 0, G_PATH_CLOSE, G_PATH_LINE, G_PATH_QUAD, G_PATH_CUBIC, G_PATH_CONIC }; /* GskPathOperation */
enum { G_FOREACH_QUAD = 1, G_FOREACH_CUBIC = 2, G_FOREACH_CONIC = 4 };                       /* GskPathForeachFlags */
enum { G_MEMORY_B8G8R8A8_PREMULTIPLIED = 0 };                                                 /* GdkMemoryFormat */

typedef gboolean (*PathForeachFunc)(int op, const GPoint *pts, gsize n_pts, float weight, gpointer user);

struct Gtk {
	bool loaded = false;
	gboolean (*path_foreach)(void *path, int flags, PathForeachFunc func, gpointer user) = nullptr;
	void (*snapshot_append_texture)(void *snapshot, void *texture, const GRect *bounds) = nullptr;
	void *(*memory_texture_new)(int w, int h, int format, void *bytes, gsize stride) = nullptr;
	void *(*bytes_new_with_free_func)(const void *data, gsize size, void (*free_func)(gpointer), gpointer user) = nullptr;
	void (*bytes_unref)(void *bytes) = nullptr;
	void *(*object_get_data)(void *obj, const char *key) = nullptr;
	void (*object_set_data_full)(void *obj, const char *key, void *data, void (*destroy)(gpointer)) = nullptr;
	void *(*object_ref)(void *obj) = nullptr;
	void (*object_unref)(void *obj) = nullptr;
	void (*texture_download)(void *texture, unsigned char *data, gsize stride) = nullptr;
	int (*texture_get_width)(void *texture) = nullptr;
	int (*texture_get_height)(void *texture) = nullptr;
};
Gtk gtk;

void gtk_load()
{
	if (gtk.loaded)
		return;
	gtk.loaded = true;
#define SYM(field, name) *(void **)&gtk.field = dlsym(RTLD_DEFAULT, name)
	SYM(path_foreach, "gsk_path_foreach");
	SYM(snapshot_append_texture, "gtk_snapshot_append_texture");
	SYM(memory_texture_new, "gdk_memory_texture_new");
	SYM(bytes_new_with_free_func, "g_bytes_new_with_free_func");
	SYM(bytes_unref, "g_bytes_unref");
	SYM(object_get_data, "g_object_get_data");
	SYM(object_set_data_full, "g_object_set_data_full");
	SYM(object_ref, "g_object_ref");
	SYM(object_unref, "g_object_unref");
	SYM(texture_download, "gdk_texture_download");
	SYM(texture_get_width, "gdk_texture_get_width");
	SYM(texture_get_height, "gdk_texture_get_height");
#undef SYM
}

bool gtk_ready()
{
	gtk_load();
	return gtk.path_foreach && gtk.snapshot_append_texture && gtk.memory_texture_new && gtk.bytes_new_with_free_func &&
	       gtk.bytes_unref && gtk.object_ref && gtk.object_unref && gtk.texture_download && gtk.texture_get_width &&
	       gtk.texture_get_height;
}

gboolean path_cb(int op, const GPoint *p, gsize n, float weight, gpointer user)
{
	SkPathBuilder *b = (SkPathBuilder *)user;
	switch (op) {
	case G_PATH_MOVE: b->moveTo(p[0].x, p[0].y); break;
	case G_PATH_CLOSE: b->close(); break;
	case G_PATH_LINE: b->lineTo(p[1].x, p[1].y); break;
	case G_PATH_QUAD: b->quadTo(p[1].x, p[1].y, p[2].x, p[2].y); break;
	case G_PATH_CUBIC: b->cubicTo(p[1].x, p[1].y, p[2].x, p[2].y, p[3].x, p[3].y); break;
	case G_PATH_CONIC: b->conicTo(p[1].x, p[1].y, p[2].x, p[2].y, weight); break;
	}
	return 1;
}

/* GskPath -> SkPath. fill_rule: GskFillRule, 0 = winding, 1 = even-odd */
bool skpath_from_gsk(void *gsk_path, int fill_rule, SkPath *out)
{
	if (!gsk_path || !gtk_ready())
		return false;
	SkPathBuilder b(fill_rule == 1 ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding);
	gtk.path_foreach(gsk_path, G_FOREACH_QUAD | G_FOREACH_CUBIC | G_FOREACH_CONIC, path_cb, &b);
	*out = b.detach();
	return true;
}

sk_sp<SkImage> shared_image(void *texture, int w, int h); /* atlroot.inc */

/* GdkTexture -> SkImage for textures whose pixels had to be copied, cached by texture pointer (GdkTextures are immutable;
 * the cache holds a reference so the pointer cannot be reused while its entry is alive). */
struct ImageEntry {
	void *texture;
	sk_sp<SkImage> image;
	size_t bytes;
};
std::list<ImageEntry> g_images; /* front = most recently used */
std::unordered_map<void *, std::list<ImageEntry>::iterator> g_image_index;
size_t g_image_bytes = 0;
size_t IMAGE_CACHE_LIMIT = 24u << 20; /* 12 MB on a TV with less than 2 GB (memory_limits) */
pthread_mutex_t g_image_lock = PTHREAD_MUTEX_INITIALIZER;

/* a frame of a video ("atl-video-frame"): shown until the next one, so in the cache it would only push out the app's
 * images (1080p: 8 MB each). Its image lives as long as the texture, for redraws of the same frame. */
sk_sp<SkImage> image_for_frame(void *texture)
{
	if (void *kept = gtk.object_get_data(texture, "atl-frame-image"))
		return sk_ref_sp((SkImage *)kept);
	int w = gtk.texture_get_width(texture), h = gtk.texture_get_height(texture);
	sk_sp<SkImage> img = shared_image(texture, w, h);
	if (!img) {
		SkBitmap bm;
		if (w <= 0 || h <= 0 || !bm.tryAllocPixels(SkImageInfo::MakeN32Premul(w, h)))
			return nullptr;
		gtk.texture_download(texture, (unsigned char *)bm.getPixels(), bm.rowBytes());
		bm.setImmutable();
		img = bm.asImage();
	}
	if (img)
		gtk.object_set_data_full(texture, "atl-frame-image", SkRef(img.get()), [](gpointer p) { ((SkImage *)p)->unref(); });
	return img;
}

sk_sp<SkImage> image_for_texture(void *texture)
{
	if (!texture || !gtk_ready())
		return nullptr;
	if (gtk.object_get_data && gtk.object_set_data_full && gtk.object_get_data(texture, "atl-video-frame"))
		return image_for_frame(texture);
	bool attach = gtk.object_get_data && gtk.object_set_data_full;
	pthread_mutex_lock(&g_image_lock);
	if (void *kept = attach ? gtk.object_get_data(texture, "atl-shared-image") : nullptr) {
		sk_sp<SkImage> img = sk_ref_sp((SkImage *)kept);
		pthread_mutex_unlock(&g_image_lock);
		return img;
	}
	auto it = g_image_index.find(texture);
	if (it != g_image_index.end()) {
		g_images.splice(g_images.begin(), g_images, it->second);
		sk_sp<SkImage> img = it->second->image;
		pthread_mutex_unlock(&g_image_lock);
		return img;
	}
	int w = gtk.texture_get_width(texture), h = gtk.texture_get_height(texture);
	/* the texture's own bytes: the image lives as long as the texture and never keeps it. In the cache it did: pictures
	 * the app had long dropped (frames it draws into bitmaps, covers scrolled away) stayed in memory, up to 256 of them */
	if (sk_sp<SkImage> shared = shared_image(texture, w, h)) {
		if (attach)
			gtk.object_set_data_full(texture, "atl-shared-image", SkRef(shared.get()), [](gpointer p) { ((SkImage *)p)->unref(); });
		pthread_mutex_unlock(&g_image_lock);
		return shared;
	}
	/* A swapped EGL frame is never reused as another frame. Retaining
	 * its texture can pin every buffer in the producer's three-buffer pool. */
	bool transient = gtk.object_get_data && gtk.object_get_data(texture, "atl-egl-frame");
	SkBitmap bm;
	if (w <= 0 || h <= 0 || !bm.tryAllocPixels(SkImageInfo::MakeN32Premul(w, h))) {
		pthread_mutex_unlock(&g_image_lock);
		return nullptr;
	}
	/* GDK_MEMORY_DEFAULT is B8G8R8A8 premultiplied on little-endian, the same bytes as Skia's N32 premul here */
	gtk.texture_download(texture, (unsigned char *)bm.getPixels(), bm.rowBytes());
	bm.setImmutable();
	sk_sp<SkImage> img = bm.asImage();
	if (transient) {
		pthread_mutex_unlock(&g_image_lock);
		return img;
	}
	size_t bytes = (size_t)w * h * 4;
	gtk.object_ref(texture);
	g_images.push_front({texture, img, bytes});
	g_image_index[texture] = g_images.begin();
	g_image_bytes += bytes;
	while (g_image_bytes > IMAGE_CACHE_LIMIT && g_images.size() > 1) {
		ImageEntry &e = g_images.back();
		g_image_bytes -= e.bytes;
		g_image_index.erase(e.texture);
		gtk.object_unref(e.texture);
		g_images.pop_back();
	}
	pthread_mutex_unlock(&g_image_lock);
	return img;
}

/* ====================================================================================================================
 * 1. the Skia canvas
 * ==================================================================================================================== */

/* scratch pixel buffers: one is lent to a view for the length of its draw() and goes back zeroed, so the memory
 * stays about one screen however many views are drawn */
struct Scratch {
	uint8_t *data;
	size_t capacity;
};
std::vector<Scratch> g_pool;
size_t g_pool_bytes = 0;
size_t POOL_LIMIT = 40u << 20; /* 12 MB on a TV with less than 2 GB (memory_limits) */
const int64_t MAX_VIEW_PIXELS = 2 * 1920 * 1080; /* a view (or picture) larger than two 1080p screens takes no pixel buffer */
pthread_mutex_t g_pool_lock = PTHREAD_MUTEX_INITIALIZER;

Scratch scratch_acquire(size_t bytes)
{
	pthread_mutex_lock(&g_pool_lock);
	int best = -1;
	for (size_t i = 0; i < g_pool.size(); i++)
		if (g_pool[i].capacity >= bytes && (best < 0 || g_pool[i].capacity < g_pool[best].capacity))
			best = (int)i;
	if (best >= 0) {
		Scratch s = g_pool[best];
		g_pool.erase(g_pool.begin() + best);
		g_pool_bytes -= s.capacity;
		pthread_mutex_unlock(&g_pool_lock);
		return s;
	}
	pthread_mutex_unlock(&g_pool_lock);
	Scratch s;
	s.capacity = bytes;
	s.data = (uint8_t *)calloc(1, bytes);
	if (!s.data)
		s.capacity = 0;
	return s;
}

void scratch_release(Scratch s)
{
	if (!s.data)
		return;
	pthread_mutex_lock(&g_pool_lock);
	if (g_pool_bytes + s.capacity > POOL_LIMIT) {
		pthread_mutex_unlock(&g_pool_lock);
		free(s.data);
		return;
	}
	g_pool.push_back(s);
	g_pool_bytes += s.capacity;
	pthread_mutex_unlock(&g_pool_lock);
}

/* texture buffers: what a flush hands to GTK (the pixels of a GdkMemoryTexture). GTK gives each back when it drops the
 * texture (the GBytes free function, on the main thread); one is kept for the next frame instead of a malloc and free
 * of up to 8 MB per frame, which glibc serves with mmap and munmap: page faults and zeroing of every page. Not zeroed:
 * a flush overwrites the part it uses. */
struct TexBuf {
	uint8_t *data;
	size_t capacity;
};
std::vector<TexBuf> g_texpool;
size_t g_texpool_bytes = 0;
const size_t TEXPOOL_LIMIT = 10u << 20; /* one full 1080p screen spare (the texture on screen is held by GTK, not here) */

TexBuf texbuf_acquire(size_t bytes)
{
	pthread_mutex_lock(&g_pool_lock);
	int best = -1;
	for (size_t i = 0; i < g_texpool.size(); i++)
		if (g_texpool[i].capacity >= bytes && (best < 0 || g_texpool[i].capacity < g_texpool[best].capacity))
			best = (int)i;
	/* a buffer more than twice as large as needed would waste its memory on a small texture */
	if (best >= 0 && g_texpool[best].capacity <= 2 * bytes + (64u << 10)) {
		TexBuf b = g_texpool[best];
		g_texpool.erase(g_texpool.begin() + best);
		g_texpool_bytes -= b.capacity;
		pthread_mutex_unlock(&g_pool_lock);
		return b;
	}
	pthread_mutex_unlock(&g_pool_lock);
	TexBuf b = {(uint8_t *)malloc(bytes), bytes};
	if (!b.data)
		b.capacity = 0;
	return b;
}

void texbuf_release(void *p)
{
	TexBuf *b = (TexBuf *)p;
	pthread_mutex_lock(&g_pool_lock);
	/* full: the smallest buffers go first */
	while (g_texpool_bytes + b->capacity > TEXPOOL_LIMIT && !g_texpool.empty()) {
		size_t s = 0;
		for (size_t i = 1; i < g_texpool.size(); i++)
			if (g_texpool[i].capacity < g_texpool[s].capacity)
				s = i;
		if (g_texpool[s].capacity > b->capacity)
			break;
		free(g_texpool[s].data);
		g_texpool_bytes -= g_texpool[s].capacity;
		g_texpool.erase(g_texpool.begin() + s);
	}
	if (g_texpool_bytes + b->capacity <= TEXPOOL_LIMIT) {
		g_texpool.push_back(*b);
		g_texpool_bytes += b->capacity;
	} else {
		free(b->data);
	}
	pthread_mutex_unlock(&g_pool_lock);
	delete b;
}

/* RAM of the machine (MB), from /proc/meminfo: 0 if unknown */
double now_ms()
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

long meminfo_mb(const char *key)
{
	FILE *f = fopen("/proc/meminfo", "r");
	if (!f)
		return 0;
	char line[128];
	long v = 0;
	size_t n = strlen(key);
	while (fgets(line, sizeof line, f))
		if (!strncmp(line, key, n) && line[n] == ':') {
			v = atol(line + n + 1) / 1024;
			break;
		}
	fclose(f);
	return v;
}

/* A 1.2 GB TV starts a big app with under 200 MB available: Skia's caches, sized for a desktop, pushed a Compose app
 * into swap thrashing until the TV's watchdog restarted it (a Compose app with Skia GPU on a 1.2 GB TV, twice). Smaller limits
 * below 2 GB of RAM; skia_trim gives memory back when webOS reports it running low. */
bool g_small_ram = false;
void memory_limits()
{
	long total = meminfo_mb("MemTotal");
	g_small_ram = total > 0 && total < 2048;
	if (g_small_ram) {
		POOL_LIMIT = 12u << 20;
		IMAGE_CACHE_LIMIT = 12u << 20;
	}
}

#ifdef ATL_SKIA_GPU
void gpu_trim(int level);
void root_trim();
#endif

/* ComponentCallbacks2 levels, as ATLMemory delivers them: 5 RUNNING_MODERATE, 10 RUNNING_LOW, 15 RUNNING_CRITICAL,
 * 20 UI_HIDDEN, 40+ BACKGROUND...COMPLETE. Everything kept only for speed goes; from RUNNING_LOW on, the GPU cache
 * budget also stays small for the rest of the app's life. */
void skia_trim(int level)
{
	size_t freed = 0;
	pthread_mutex_lock(&g_pool_lock);
	for (TexBuf &b : g_texpool)
		free(b.data);
	freed += g_texpool_bytes;
	g_texpool.clear();
	g_texpool_bytes = 0;
	for (Scratch &b : g_pool)
		free(b.data);
	freed += g_pool_bytes;
	g_pool.clear();
	g_pool_bytes = 0;
	pthread_mutex_unlock(&g_pool_lock);
	pthread_mutex_lock(&g_image_lock);
	size_t keep = level >= 10 ? 0 : IMAGE_CACHE_LIMIT / 2;
	while (g_image_bytes > keep && !g_images.empty()) {
		ImageEntry &e = g_images.back();
		g_image_bytes -= e.bytes;
		freed += e.bytes;
		g_image_index.erase(e.texture);
		if (gtk.object_unref)
			gtk.object_unref(e.texture);
		g_images.pop_back();
	}
	pthread_mutex_unlock(&g_image_lock);
	if (level >= 10)
		SkGraphics::PurgeAllCaches();
	else
		SkGraphics::PurgeFontCache();
#ifdef ATL_SKIA_GPU
	gpu_trim(level);
	root_trim();
#endif
	malloc_trim(0);
	fprintf(stderr, "atlskia: memory low (level %d): %zu MB of buffers and images released\n", level, freed >> 20);
}

sk_sp<SkFontMgr> g_fontmgr;
sk_sp<SkTypeface> g_typeface;
std::string g_family; /* GTK's font family, which fallback for missing code points starts from, as in Pango */
std::unordered_map<uint32_t, sk_sp<SkTypeface>> g_fallback; /* code point -> typeface (null = none) */
pthread_once_t g_skia_once = PTHREAD_ONCE_INIT;

/* The font GTK draws and measures text with: Pango resolves GTK's font setting (gtk-font-name, default "Sans 10")
 * through fontconfig, and ATL measures all text (Paint.measureText, Layout) with it. Skia has to draw with the very
 * same font file, or text it draws is wider or narrower than the space measured for it (Compose cut the last letters off words
 * on an LG TV, where "Sans" is LG's narrow font while fontconfig's "sans-serif" is DejaVu Sans). The face is taken
 * from Pango's own font (its HarfBuzz face's file data); if that is not available, by the family name Pango chose. */
sk_sp<SkTypeface> pango_typeface(std::string *family_out, std::string *setting_out)
{
	typedef void *P;
	auto f = [](const char *n) { return dlsym(RTLD_DEFAULT, n); };
	P (*settings_get_default)() = (P (*)())f("gtk_settings_get_default");
	void (*object_get)(P, const char *, ...) = (void (*)(P, const char *, ...))f("g_object_get");
	void (*object_unref)(P) = (void (*)(P))f("g_object_unref");
	void (*g_free_)(P) = (void (*)(P))f("g_free");
	int (*is_owner)(P) = (int (*)(P))f("g_main_context_is_owner");
	P (*default_main)() = (P (*)())f("g_main_context_default");
	P (*desc_from_string)(const char *) = (P (*)(const char *))f("pango_font_description_from_string");
	void (*desc_free)(P) = (void (*)(P))f("pango_font_description_free");
	P (*fm_default)() = (P (*)())f("pango_cairo_font_map_get_default");
	P (*fm_create_context)(P) = (P (*)(P))f("pango_font_map_create_context");
	P (*fm_load_font)(P, P, P) = (P (*)(P, P, P))f("pango_font_map_load_font");
	P (*font_describe)(P) = (P (*)(P))f("pango_font_describe");
	const char *(*desc_get_family)(P) = (const char *(*)(P))f("pango_font_description_get_family");
	P (*font_get_hb_font)(P) = (P (*)(P))f("pango_font_get_hb_font");
	P (*hb_font_get_face)(P) = (P (*)(P))f("hb_font_get_face");
	P (*hb_face_reference_blob)(P) = (P (*)(P))f("hb_face_reference_blob");
	unsigned (*hb_face_get_index)(P) = (unsigned (*)(P))f("hb_face_get_index");
	const char *(*hb_blob_get_data)(P, unsigned *) = (const char *(*)(P, unsigned *))f("hb_blob_get_data");
	void (*hb_blob_destroy)(P) = (void (*)(P))f("hb_blob_destroy");
	if (!desc_from_string || !desc_free || !fm_default || !fm_create_context || !fm_load_font || !object_unref)
		return nullptr;
	/* GtkSettings belongs to the main thread; elsewhere GTK's default */
	char *name = nullptr;
	if (settings_get_default && object_get && is_owner && default_main && is_owner(default_main())) {
		P st = settings_get_default();
		if (st)
			object_get(st, "gtk-font-name", &name, (void *)nullptr);
	}
	if (setting_out)
		*setting_out = name && *name ? name : "Sans 10 (GTK's default)";
	P desc = desc_from_string(name && *name ? name : "Sans 10");
	if (name && g_free_)
		g_free_(name);
	P fm = fm_default();
	P ctx = fm ? fm_create_context(fm) : nullptr;
	P font = ctx ? fm_load_font(fm, ctx, desc) : nullptr;
	sk_sp<SkTypeface> face;
	if (font && font_get_hb_font && hb_font_get_face && hb_face_reference_blob && hb_face_get_index && hb_blob_get_data &&
	    hb_blob_destroy) {
		P hbf = font_get_hb_font(font); /* owned by the font */
		P hface = hbf ? hb_font_get_face(hbf) : nullptr;
		P blob = hface ? hb_face_reference_blob(hface) : nullptr;
		unsigned len = 0;
		const char *data = blob ? hb_blob_get_data(blob, &len) : nullptr;
		if (data && len) {
			struct Rel { void (*destroy)(void *); void *blob; };
			Rel *rel = new Rel{hb_blob_destroy, blob};
			sk_sp<SkData> d = SkData::MakeWithProc(data, len, [](const void *, void *ctx) {
				Rel *r = (Rel *)ctx;
				r->destroy(r->blob);
				delete r;
			}, rel);
			face = g_fontmgr->makeFromData(d, (int)hb_face_get_index(hface));
		} else if (blob) {
			hb_blob_destroy(blob);
		}
	}
	std::string family;
	if (font && font_describe && desc_get_family) {
		P fd = font_describe(font);
		if (fd) {
			const char *fam = desc_get_family(fd);
			if (fam)
				family = fam;
			desc_free(fd);
		}
	}
	if (!face && !family.empty())
		face = g_fontmgr->matchFamilyStyle(family.c_str(), SkFontStyle());
	if (font)
		object_unref(font);
	if (ctx)
		object_unref(ctx);
	desc_free(desc);
	if (family_out)
		*family_out = family;
	return face;
}

void skia_init()
{
	memory_limits();
	SkGraphics::SetFontCacheLimit(2u << 20);
	SkGraphics::SetResourceCacheTotalByteLimit(6u << 20);
	g_fontmgr = SkFontMgr_New_FontConfig(nullptr, SkFontScanner_Make_FreeType());
	if (g_fontmgr) {
		std::string &family = g_family, setting;
		g_typeface = pango_typeface(&family, &setting);
		if (g_typeface) {
			SkString name;
			g_typeface->getFamilyName(&name);
			fprintf(stderr, "atlskia: text in GTK's font \"%s\": %s (%s)\n", setting.c_str(), family.c_str(), name.c_str());
		} else {
			fprintf(stderr, "atlskia: GTK's font not found through Pango: text in fontconfig's sans-serif\n");
			g_typeface = g_fontmgr->matchFamilyStyle("sans-serif", SkFontStyle());
		}
		if (!g_typeface)
			g_typeface = g_fontmgr->matchFamilyStyle(nullptr, SkFontStyle());
	}
}

struct Layer {
	bool layer;
	SkIRect dev; /* device bounds of a layer (what its restore composites) */
};

/* save/restore/matrix/clip calls made before the view draws anything through Skia: kept on a canvas without pixels
 * (queries are answered from it) and replayed onto the real one when the first draw needs pixels. Most views only move
 * the matrix and hand over to GTK (background, drawables, children) and so never take a buffer. */
struct StateOp {
	enum Kind { SAVE, RESTORE, CONCAT, SET_MATRIX, CLIP_RECT, CLIP_PATH } kind;
	SkMatrix m;
	SkRect r;
	SkPath path;
	bool out;
};

struct Ctx {
	Scratch scratch = {nullptr, 0};
	sk_sp<SkSurface> surface;
	SkCanvas *canvas = nullptr;
	std::unique_ptr<SkPictureRecorder> rec; /* a Picture being recorded: canvas is the recorder's, there is no pixel buffer */
	std::unique_ptr<SkCanvas> state;  /* no pixels: between nBegin and the first draw */
	std::vector<StateOp> log;         /* what was done to `state`, to replay */
	std::vector<size_t> log_saves;    /* log index of each open save */
	int width = 0, height = 0;
	bool active = false; /* between nBegin and nEnd; the pixel buffer is taken at the first operation */
	SkIRect dirty = SkIRect::MakeEmpty();
	std::vector<Layer> stack;
	SkPaint paint;
	float text_size = 14;
	int text_align = 0; /* 0 left, 1 center, 2 right */
	bool gpu = false;   /* surface is a GPU render target (ATL_SKIA_GPU=1), scratch is unused */
	bool gpu_fresh = false; /* its texture went to GTK at a flush: a cleared one is needed before the next draw */
	/* whole-window drawing (atlroot.inc): the view records what it draws into pictures, no pixels. `state` and `log`
	 * stay alive the whole draw, so a picture started after a flush begins with the canvas' matrix, clips and saves */
	bool pic = false;
	std::unique_ptr<SkPictureRecorder> prec;
	bool live = false; /* it recorded live references: the picture can change without being recorded again */
};

/* changes of live content (render nodes' properties and recordings); video marks change without notice */
unsigned long g_live_gen = 0;
bool g_live_video = false;

int g_root_depth = 0; /* inside a window that Skia draws whole (atlroot.inc): views record pictures */
void root_trim();

#ifdef ATL_SKIA_GPU
/* ---- GPU drawing (ATL_SKIA_GPU=1, a test): Skia's Ganesh draws a view on the TV's GLES into a GL texture that GTK's
 * GL renderer shows as it is (GdkGLTextureBuilder, with a fence), instead of CPU pixels copied into a memory texture.
 * Only when GTK itself renders with GL; otherwise views draw on the CPU as before. One GdkGLContext of our own, sharing
 * GTK's; everything runs on the GTK main thread. */
typedef void (*GDestroy)(void *);
struct Gpu {
	int state = 0; /* 0 not decided yet, 1 on, -1 off */
	void *glctx = nullptr;
	sk_sp<GrDirectContext> gr;
	void *egl = nullptr, *gles = nullptr;
	void *(*egl_proc)(const char *) = nullptr;
	void *(*FenceSync)(unsigned, unsigned) = nullptr;
	void (*DeleteSync)(void *) = nullptr;
	void (*Flush)(void) = nullptr;
	void (*GenFramebuffers)(int, unsigned *) = nullptr;
	void (*BindFramebuffer)(unsigned, unsigned) = nullptr;
	void (*FramebufferTexture2D)(unsigned, unsigned, unsigned, unsigned, int) = nullptr;
	void (*ClearColor)(float, float, float, float) = nullptr;
	void (*Clear)(unsigned) = nullptr;
	void (*Disable)(unsigned) = nullptr;
	void (*ColorMask)(unsigned char, unsigned char, unsigned char, unsigned char) = nullptr;
	const unsigned char *(*GetString)(unsigned) = nullptr;
	unsigned fbo = 0;
	bool shared_gtk = false; /* glctx is GTK's renderer's context */
	void (*UseProgram)(unsigned) = nullptr;
	void (*BindVertexArray)(unsigned) = nullptr;
	void (*BindBuffer)(unsigned, unsigned) = nullptr;
	void (*ActiveTexture)(unsigned) = nullptr;
	void (*BindTexture)(unsigned, unsigned) = nullptr;
	void (*BindSampler)(unsigned, unsigned) = nullptr;
	void (*PixelStorei)(unsigned, int) = nullptr;
	void (*BlendEquation)(unsigned) = nullptr;
	void (*BlendFunc)(unsigned, unsigned) = nullptr;
	void (*Enable)(unsigned) = nullptr;
	void (*DepthMask)(unsigned char) = nullptr;
	void (*StencilMask)(unsigned) = nullptr;
	void (*FrontFace)(unsigned) = nullptr;
	void (*make_current)(void *) = nullptr;
	void *(*builder_new)(void) = nullptr;
	void (*b_context)(void *, void *) = nullptr;
	void (*b_id)(void *, unsigned) = nullptr;
	void (*b_width)(void *, int) = nullptr;
	void (*b_height)(void *, int) = nullptr;
	void (*b_format)(void *, int) = nullptr;
	void (*b_sync)(void *, void *) = nullptr;
	void *(*b_build)(void *, GDestroy, void *) = nullptr;
	void (*b_update_texture)(void *, void *) = nullptr; /* optional, with b_update_region and the two of cairo */
	void (*b_update_region)(void *, void *) = nullptr;
	void *(*region_new)(const int *, int) = nullptr;
	void (*region_free)(void *) = nullptr;
	void (*push_clip)(void *, const GRect *) = nullptr;
	void (*pop)(void *) = nullptr;
	/* textures GTK gave back: their image and fence are dropped when our context is current again (GTK frees a
	 * texture while its own context is current, inside its render) */
	struct Held { sk_sp<SkImage> img; void *sync; };
	std::vector<Held *> done;
	unsigned long flushes = 0;
	/* ATL_SKIA_GPU_STATS=1: where the time goes, logged every 120 views */
	bool stats = false;
	double t_surface = 0, t_submit = 0, t_hand = 0, t_clear = 0;
	unsigned long views = 0, fl = 0;
};
Gpu g_gpu;

GrGLFuncPtr gl_get(void *, const char *name)
{
	void *f = g_gpu.egl_proc ? g_gpu.egl_proc(name) : nullptr;
	if (!f && g_gpu.gles)
		f = dlsym(g_gpu.gles, name);
	if (!f && g_gpu.egl)
		f = dlsym(g_gpu.egl, name);
	if (!f)
		f = dlsym(RTLD_DEFAULT, name);
	return (GrGLFuncPtr)f;
}

/* Skia's compiled GPU programs kept on disk between launches (the first frame of a Compose app took 330-500 ms on the TV, most of
 * it compiling shaders). One file per program in the app's data dir, under the GL driver's version so that a firmware
 * update starts afresh; Skia compiles again whatever does not load. At most 4 MB. ATL_SKIA_SHADER_CACHE=0: off. */
struct DiskCache : public GrContextOptions::PersistentCache {
	std::string dir;
	size_t bytes = 0;
	unsigned loaded = 0, stored = 0;
	static uint64_t fnv(const SkData &k)
	{
		uint64_t h = 1469598103934665603ull;
		const uint8_t *p = k.bytes();
		for (size_t i = 0; i < k.size(); i++)
			h = (h ^ p[i]) * 1099511628211ull;
		return h;
	}
	std::string path(const SkData &key)
	{
		char n[32];
		snprintf(n, sizeof n, "/%016llx", (unsigned long long)fnv(key));
		return dir + n;
	}
	/* file: key size (4 bytes), key, data */
	sk_sp<SkData> load(const SkData &key) override
	{
		FILE *f = fopen(path(key).c_str(), "rb");
		if (!f)
			return nullptr;
		sk_sp<SkData> out;
		uint32_t ks = 0;
		if (fread(&ks, 4, 1, f) == 1 && ks == key.size()) {
			std::vector<uint8_t> k(ks);
			if (fread(k.data(), 1, ks, f) == ks && !memcmp(k.data(), key.data(), ks)) {
				long pos = ftell(f);
				fseek(f, 0, SEEK_END);
				long end = ftell(f);
				fseek(f, pos, SEEK_SET);
				if (end > pos) {
					sk_sp<SkData> d = SkData::MakeUninitialized(end - pos);
					if (fread(d->writable_data(), 1, d->size(), f) == d->size()) {
						out = d;
						loaded++;
					}
				}
			}
		}
		fclose(f);
		return out;
	}
	void store(const SkData &key, const SkData &data) override
	{
		if (bytes + data.size() > (4u << 20))
			return;
		std::string p = path(key), tmp = p + ".tmp";
		FILE *f = fopen(tmp.c_str(), "wb");
		if (!f)
			return;
		uint32_t ks = key.size();
		bool ok = fwrite(&ks, 4, 1, f) == 1 && fwrite(key.data(), 1, ks, f) == ks &&
		          fwrite(data.data(), 1, data.size(), f) == data.size();
		ok = fclose(f) == 0 && ok;
		if (ok && rename(tmp.c_str(), p.c_str()) == 0) {
			bytes += data.size();
			stored++;
		} else {
			remove(tmp.c_str());
		}
	}
};
DiskCache *g_disk_cache = nullptr;

void mkdirs(const std::string &path)
{
	for (size_t i = 1; i <= path.size(); i++)
		if (i == path.size() || path[i] == '/')
			mkdir(path.substr(0, i).c_str(), 0700);
}

DiskCache *disk_cache(const char *gl_version)
{
	const char *e = getenv("ATL_SKIA_SHADER_CACHE");
	if (e && !strcmp(e, "0"))
		return nullptr;
	std::string dir;
	if (e && *e)
		dir = e;
	else if (getenv("ANDROID_APP_DATA_DIR"))
		dir = std::string(getenv("ANDROID_APP_DATA_DIR")) + "/cache/atlskia-shaders";
	else if (getenv("HOME"))
		dir = std::string(getenv("HOME")) + "/.cache/atlskia-shaders";
	else
		return nullptr;
	char v[24];
	snprintf(v, sizeof v, "/%08x", (unsigned)DiskCache::fnv(*SkData::MakeWithCString(gl_version ? gl_version : "?")));
	dir += v;
	mkdirs(dir);
	DiskCache *c = new DiskCache();
	c->dir = dir;
	return c;
}

void gpu_off(const char *why)
{
	g_gpu.state = -1;
	fprintf(stderr, "atlskia: GPU drawing off (%s): views draw on the CPU\n", why);
}

/* true when Skia draws on the GPU; decided once, at the first view drawn after a window is realized */
bool gpu_ready()
{
	if (g_gpu.state)
		return g_gpu.state > 0;
	const char *e = getenv("ATL_SKIA_GPU");
	if (!e || strcmp(e, "1")) {
		g_gpu.state = -1;
		return false;
	}
	void *(*tops)(void) = (void *(*)(void))dlsym(RTLD_DEFAULT, "gtk_window_list_toplevels");
	void *(*renderer)(void *) = (void *(*)(void *))dlsym(RTLD_DEFAULT, "gtk_native_get_renderer");
	const char *(*tname)(void *) = (const char *(*)(void *))dlsym(RTLD_DEFAULT, "g_type_name_from_instance");
	void (*lfree)(void *) = (void (*)(void *))dlsym(RTLD_DEFAULT, "g_list_free");
	if (!tops || !renderer || !tname || !lfree) {
		gpu_off("GTK functions missing");
		return false;
	}
	struct GL { void *data; GL *next, *prev; } *l = (GL *)tops();
	const char *rn = nullptr;
	void *gtk_renderer = nullptr;
	for (GL *i = l; i && !rn; i = i->next) {
		void *r = renderer(i->data);
		if (r) {
			rn = tname(r);
			gtk_renderer = r;
		}
	}
	lfree(l);
	if (!rn)
		return false; /* no realized window yet: this view draws on the CPU, ask again at the next one */
	if (!strstr(rn, "GL")) {
		char why[96];
		snprintf(why, sizeof why, "GTK renders with %s, not GL", rn);
		gpu_off(why);
		return false;
	}
#define GSYM(field, name) *(void **)&g_gpu.field = dlsym(RTLD_DEFAULT, name)
	void *(*display_default)(void) = (void *(*)(void))dlsym(RTLD_DEFAULT, "gdk_display_get_default");
	void *(*create_ctx)(void *, void **) = (void *(*)(void *, void **))dlsym(RTLD_DEFAULT, "gdk_display_create_gl_context");
	int (*realize)(void *, void **) = (int (*)(void *, void **))dlsym(RTLD_DEFAULT, "gdk_gl_context_realize");
	GSYM(make_current, "gdk_gl_context_make_current");
	GSYM(builder_new, "gdk_gl_texture_builder_new");
	GSYM(b_context, "gdk_gl_texture_builder_set_context");
	GSYM(b_id, "gdk_gl_texture_builder_set_id");
	GSYM(b_width, "gdk_gl_texture_builder_set_width");
	GSYM(b_height, "gdk_gl_texture_builder_set_height");
	GSYM(b_format, "gdk_gl_texture_builder_set_format");
	GSYM(b_sync, "gdk_gl_texture_builder_set_sync");
	GSYM(b_build, "gdk_gl_texture_builder_build");
	GSYM(b_update_texture, "gdk_gl_texture_builder_set_update_texture");
	GSYM(b_update_region, "gdk_gl_texture_builder_set_update_region");
	GSYM(region_new, "cairo_region_create_rectangles");
	GSYM(region_free, "cairo_region_destroy");
	GSYM(push_clip, "gtk_snapshot_push_clip");
	GSYM(pop, "gtk_snapshot_pop");
#undef GSYM
	if (!display_default || !create_ctx || !realize || !g_gpu.make_current || !g_gpu.builder_new || !g_gpu.b_build ||
	    !g_gpu.b_sync || !g_gpu.push_clip || !g_gpu.pop) {
		gpu_off("GDK GL functions missing");
		return false;
	}
	void *err = nullptr;
	long gpu_before = meminfo_mb("GPUTotal");
	/* Skia draws in GTK's own GL context (its window renderer's). On the TV's PowerVR every GL context that draws gets
	 * buffers of its own in the driver: a context of Skia's own cost a Compose app some 20 MB more GPU memory than Standard
	 * drawing. GTK does not export that context; ATL bundles GTK 4.18, whose GskGpuRenderer keeps it as the second
	 * field of its private data. Skia's state is reset before each frame and GL's put back to what GTK expects after.
	 * ATL_SKIA_GPU_OWN_CONTEXT=1, or anything unexpected: a context of Skia's own, shared with GTK's. */
	g_gpu.glctx = nullptr;
	const char *own = getenv("ATL_SKIA_GPU_OWN_CONTEXT");
	if (!(own && !strcmp(own, "1")) && gtk_renderer) {
		unsigned long (*from_name)(const char *) = (unsigned long (*)(const char *))dlsym(RTLD_DEFAULT, "g_type_from_name");
		void *(*get_private)(void *, unsigned long) = (void *(*)(void *, unsigned long))dlsym(RTLD_DEFAULT, "g_type_instance_get_private");
		int (*is_a)(void *, unsigned long) = (int (*)(void *, unsigned long))dlsym(RTLD_DEFAULT, "g_type_check_instance_is_a");
		unsigned long (*glctx_type)(void) = (unsigned long (*)(void))dlsym(RTLD_DEFAULT, "gdk_gl_context_get_type");
		unsigned long gpu_type = from_name ? from_name("GskGpuRenderer") : 0;
		if (gpu_type && get_private && is_a && glctx_type && is_a(gtk_renderer, gpu_type)) {
			void **priv = (void **)get_private(gtk_renderer, gpu_type);
			void *ctx = priv ? priv[1] : nullptr;
			if (ctx && is_a(ctx, glctx_type())) {
				g_gpu.glctx = gtk.object_ref(ctx);
				g_gpu.shared_gtk = true;
			}
		}
	}
	if (!g_gpu.glctx) {
		g_gpu.glctx = create_ctx(display_default(), &err);
		if (!g_gpu.glctx || !realize(g_gpu.glctx, &err)) {
			gpu_off("no GL context of our own");
			return false;
		}
	}
	g_gpu.make_current(g_gpu.glctx);
	g_gpu.egl = dlopen("libEGL.so.1", RTLD_NOW | RTLD_NOLOAD);
	g_gpu.gles = dlopen("libGLESv2.so.2", RTLD_NOW | RTLD_NOLOAD);
	if (g_gpu.egl)
		*(void **)&g_gpu.egl_proc = dlsym(g_gpu.egl, "eglGetProcAddress");
#define GLF(field, name) *(void **)&g_gpu.field = (void *)gl_get(nullptr, name)
	GLF(FenceSync, "glFenceSync");
	GLF(DeleteSync, "glDeleteSync");
	GLF(Flush, "glFlush");
	GLF(GenFramebuffers, "glGenFramebuffers");
	GLF(BindFramebuffer, "glBindFramebuffer");
	GLF(FramebufferTexture2D, "glFramebufferTexture2D");
	GLF(ClearColor, "glClearColor");
	GLF(Clear, "glClear");
	GLF(Disable, "glDisable");
	GLF(ColorMask, "glColorMask");
	GLF(GetString, "glGetString");
	GLF(UseProgram, "glUseProgram");
	GLF(BindVertexArray, "glBindVertexArray");
	GLF(BindBuffer, "glBindBuffer");
	GLF(ActiveTexture, "glActiveTexture");
	GLF(BindTexture, "glBindTexture");
	GLF(BindSampler, "glBindSampler");
	GLF(PixelStorei, "glPixelStorei");
	GLF(BlendEquation, "glBlendEquation");
	GLF(BlendFunc, "glBlendFunc");
	GLF(Enable, "glEnable");
	GLF(DepthMask, "glDepthMask");
	GLF(StencilMask, "glStencilMask");
	GLF(FrontFace, "glFrontFace");
#undef GLF
	if (g_gpu.shared_gtk && (!g_gpu.UseProgram || !g_gpu.BindVertexArray || !g_gpu.BindBuffer || !g_gpu.ActiveTexture ||
	                         !g_gpu.BindTexture || !g_gpu.BindSampler || !g_gpu.PixelStorei || !g_gpu.BlendEquation ||
	                         !g_gpu.BlendFunc || !g_gpu.Enable || !g_gpu.DepthMask || !g_gpu.StencilMask || !g_gpu.FrontFace)) {
		gpu_off("GL functions missing");
		return false;
	}
	if (!g_gpu.FenceSync || !g_gpu.DeleteSync || !g_gpu.Flush || !g_gpu.GenFramebuffers || !g_gpu.BindFramebuffer ||
	    !g_gpu.FramebufferTexture2D || !g_gpu.ClearColor || !g_gpu.Clear || !g_gpu.Disable || !g_gpu.ColorMask) {
		gpu_off("GL functions missing");
		return false;
	}
	sk_sp<const GrGLInterface> iface = GrGLMakeAssembledGLESInterface(nullptr, gl_get);
	if (!iface) {
		gpu_off("Skia could not assemble the GLES interface");
		return false;
	}
	/* the glyph atlas: 8 MB at most by default, 2 MB below 2 GB of RAM (a TV's interface uses few sizes) */
	GrContextOptions opts;
	const unsigned char *glv = g_gpu.GetString ? g_gpu.GetString(0x1F02 /* GL_VERSION */) : nullptr;
	g_disk_cache = disk_cache(glv ? (const char *)glv : nullptr);
	if (g_disk_cache)
		opts.fPersistentCache = g_disk_cache;
	if (g_small_ram) {
		opts.fGlyphCacheTextureMaximumBytes = 2048 * 1024;
		/* no stencil or multisample buffers next to the window's surface (8 MB each at 1080p on a 1.2 GB TV): clips
		 * and paths that would need them are masked on the CPU */
		opts.fAvoidStencilBuffers = true;
		opts.fInternalMultisampleCount = 0;
	}
	g_gpu.gr = GrDirectContexts::MakeGL(iface, opts);
	if (!g_gpu.gr) {
		gpu_off("Skia could not make a GL context");
		return false;
	}
	/* 32 MB: below it the benchmark's pictures were uploaded again every frame (85 -> 46 fps on the TV). With little
	 * memory available at the start (a 1.2 GB TV running a big app) 16 MB, and skia_trim lowers it when memory runs low */
	const char *mb = getenv("ATL_SKIA_GPU_CACHE_MB");
	long avail = meminfo_mb("MemAvailable");
	size_t budget = mb ? (size_t)atoi(mb) : (g_small_ram && avail > 0 && avail < 400 ? 16 : 32);
	g_gpu.gr->setResourceCacheLimit(budget << 20);
	g_gpu.GenFramebuffers(1, &g_gpu.fbo);
	g_gpu.stats = getenv("ATL_SKIA_GPU_STATS") != nullptr;
	g_gpu.state = 1;
	const unsigned char *rs = g_gpu.GetString ? g_gpu.GetString(0x1F01 /* GL_RENDERER */) : nullptr;
	const unsigned char *vs = g_gpu.GetString ? g_gpu.GetString(0x1F02 /* GL_VERSION */) : nullptr;
	fprintf(stderr, "atlskia: GPU drawing on (GTK %s; %s; %s) in %s, GPUTotal %ld MB (%+ld)\n", rn,
	        rs ? (const char *)rs : "?", vs ? (const char *)vs : "?",
	        g_gpu.shared_gtk ? "GTK's GL context" : "a GL context of its own", meminfo_mb("GPUTotal"),
	        meminfo_mb("GPUTotal") - gpu_before);
	return true;
}

void gpu_current();
void gpu_done();

/* memory low: the GPU cache (textures of images, paths, glyphs) is freed; from RUNNING_LOW the budget stays 8 MB */
void gpu_trim(int level)
{
	if (g_gpu.state != 1 || !g_gpu.gr)
		return;
	gpu_current();
	size_t bytes = 0;
	g_gpu.gr->getResourceCacheUsage(nullptr, &bytes);
	if (level >= 10) {
		g_gpu.gr->setResourceCacheLimit(8u << 20);
		g_gpu.gr->freeGpuResources();
	} else {
		g_gpu.gr->purgeUnlockedResources(GrPurgeResourceOptions::kAllResources);
	}
	gpu_done();
	fprintf(stderr, "atlskia: memory low (level %d): GPU cache of %zu MB freed\n", level, bytes >> 20);
}

/* our context current, and what GTK gave back since released */
void gpu_current()
{
	g_gpu.make_current(g_gpu.glctx);
	/* GTK drew with the context since: whatever Skia remembers of the GL state is stale */
	if (g_gpu.shared_gtk && g_gpu.gr)
		g_gpu.gr->resetContext();
	for (Gpu::Held *h : g_gpu.done) {
		if (h->sync)
			g_gpu.DeleteSync(h->sync);
		delete h;
	}
	g_gpu.done.clear();
}

std::vector<void *> g_borrowed; /* textures of the app that the frame being drawn samples (image_to_draw) */

/* Skia is done with GTK's context for now: GL state back to what GTK's renderer expects (it sets its program, buffers,
 * textures, samplers, viewport, scissor, blend function and framebuffer itself, the rest it takes as GL's defaults) */
void gpu_done()
{
	for (void *t : g_borrowed) /* the frame is submitted: the app may draw into them again */
		gtk.object_unref(t);
	g_borrowed.clear();
	if (!g_gpu.shared_gtk || g_gpu.state != 1)
		return;
	g_gpu.BindFramebuffer(0x8D40 /* GL_FRAMEBUFFER */, 0);
	g_gpu.UseProgram(0);
	g_gpu.BindVertexArray(0);
	g_gpu.BindBuffer(0x8892 /* GL_ARRAY_BUFFER */, 0);
	g_gpu.BindBuffer(0x88EC /* GL_PIXEL_UNPACK_BUFFER */, 0);
	g_gpu.BindBuffer(0x88EB /* GL_PIXEL_PACK_BUFFER */, 0);
	for (unsigned i = 0; i < 8; i++) {
		g_gpu.ActiveTexture(0x84C0 /* GL_TEXTURE0 */ + i);
		g_gpu.BindTexture(0x0DE1 /* GL_TEXTURE_2D */, 0);
		g_gpu.BindSampler(i, 0);
	}
	g_gpu.ActiveTexture(0x84C0);
	g_gpu.PixelStorei(0x0CF5 /* GL_UNPACK_ALIGNMENT */, 4);
	g_gpu.PixelStorei(0x0CF2 /* GL_UNPACK_ROW_LENGTH */, 0);
	g_gpu.PixelStorei(0x0CF4 /* GL_UNPACK_SKIP_ROWS */, 0);
	g_gpu.PixelStorei(0x0CF3 /* GL_UNPACK_SKIP_PIXELS */, 0);
	g_gpu.PixelStorei(0x0D05 /* GL_PACK_ALIGNMENT */, 4);
	g_gpu.PixelStorei(0x0D02 /* GL_PACK_ROW_LENGTH */, 0);
	g_gpu.Disable(0x0B90 /* GL_STENCIL_TEST */);
	g_gpu.Disable(0x0B44 /* GL_CULL_FACE */);
	g_gpu.Disable(0x0B71 /* GL_DEPTH_TEST */);
	g_gpu.Disable(0x8037 /* GL_POLYGON_OFFSET_FILL */);
	g_gpu.Disable(0x809E /* GL_SAMPLE_ALPHA_TO_COVERAGE */);
	g_gpu.Enable(0x0BE2 /* GL_BLEND */);
	g_gpu.BlendEquation(0x8006 /* GL_FUNC_ADD */);
	g_gpu.BlendFunc(1 /* GL_ONE */, 0x0303 /* GL_ONE_MINUS_SRC_ALPHA */);
	g_gpu.ColorMask(1, 1, 1, 1);
	g_gpu.DepthMask(1);
	g_gpu.StencilMask(0xFFFFFFFF);
	g_gpu.FrontFace(0x0901 /* GL_CCW */);
}

void gpu_texture_released(void *p)
{
	g_gpu.done.push_back((Gpu::Held *)p);
}

/* a texture of w x h for Skia to draw into: cleared, whatever the canvas clip is (a fresh render target, or the one
 * Skia gives for a surface whose previous content GTK now holds) */
void gpu_clear_texture(unsigned tex)
{
	g_gpu.BindFramebuffer(0x8D40 /* GL_FRAMEBUFFER */, g_gpu.fbo);
	g_gpu.FramebufferTexture2D(0x8D40, 0x8CE0 /* GL_COLOR_ATTACHMENT0 */, 0x0DE1 /* GL_TEXTURE_2D */, tex, 0);
	g_gpu.Disable(0x0C11 /* GL_SCISSOR_TEST */);
	g_gpu.ColorMask(1, 1, 1, 1);
	g_gpu.ClearColor(0, 0, 0, 0);
	g_gpu.Clear(0x4000 /* GL_COLOR_BUFFER_BIT */);
	g_gpu.BindFramebuffer(0x8D40, 0);
	g_gpu.gr->resetContext(kRenderTarget_GrGLBackendState | kView_GrGLBackendState | kMisc_GrGLBackendState);
}

sk_sp<SkSurface> gpu_surface(int w, int h)
{
	double t0 = now_ms();
	gpu_current();
	sk_sp<SkSurface> s = SkSurfaces::RenderTarget(g_gpu.gr.get(), skgpu::Budgeted::kYes,
	                                              SkImageInfo::Make(w, h, kRGBA_8888_SkColorType, kPremul_SkAlphaType), 0,
	                                              kTopLeft_GrSurfaceOrigin, nullptr);
	if (s)
		s->getCanvas()->clear(SK_ColorTRANSPARENT);
	gpu_done();
	g_gpu.t_surface += now_ms() - t0;
	return s;
}

/* what the view drew since the last flush, to GTK as a GL texture. Only the drawn part: a view that GTK draws between
 * (children, drawables, text layouts) flushes before each of them, and Compose's layers are child views, so a frame
 * of a Compose app flushed some 30 times; a full-screen texture each (8 MB) took a 1.2 GB TV's GPU memory from 103 to 346 MB
 * in 4 s, until the TV restarted. A drawn part smaller than the view is copied into a texture of its own size and
 * the view's texture is cleared and drawn into again; a full one is handed over as it is (the surface then gets a
 * fresh texture). */
void gpu_flush(Ctx *c, void *snapshot, bool last)
{
	double t0 = now_ms();
	gpu_current();
	SkIRect d = c->dirty;
	if (!d.intersect(SkIRect::MakeWH(c->width, c->height))) {
		c->dirty = SkIRect::MakeEmpty();
		return;
	}
	bool whole = d == SkIRect::MakeWH(c->width, c->height);
	sk_sp<SkImage> img = whole ? c->surface->makeImageSnapshot() : c->surface->makeImageSnapshot(d);
	g_gpu.gr->flushAndSubmit(c->surface.get(), GrSyncCpu::kNo);
	double t1 = now_ms();
	g_gpu.t_submit += t1 - t0;
	g_gpu.fl++;
	GrBackendTexture bt;
	GrGLTextureInfo ti;
	if (!img || !SkImages::GetBackendTextureFromImage(img.get(), &bt, false) || !GrBackendTextures::GetGLTextureInfo(bt, &ti))
		return;
	Gpu::Held *h = new Gpu::Held{img, g_gpu.FenceSync(0x9117 /* GL_SYNC_GPU_COMMANDS_COMPLETE */, 0)};
	g_gpu.Flush();
	void *b = g_gpu.builder_new();
	g_gpu.b_context(b, g_gpu.glctx);
	g_gpu.b_id(b, ti.fID);
	g_gpu.b_width(b, img->width());
	g_gpu.b_height(b, img->height());
	g_gpu.b_format(b, 2 /* GDK_MEMORY_R8G8B8A8_PREMULTIPLIED */);
	if (h->sync)
		g_gpu.b_sync(b, h->sync);
	void *tex = g_gpu.b_build(b, gpu_texture_released, h);
	gtk.object_unref(b);
	if (!tex) {
		g_gpu.done.push_back(h);
		return;
	}
	GRect at = {(float)d.fLeft, (float)d.fTop, (float)d.width(), (float)d.height()};
	gtk.snapshot_append_texture(snapshot, tex, &at);
	gtk.object_unref(tex);
	c->dirty = SkIRect::MakeEmpty();
	g_gpu.flushes++;
	g_gpu.t_hand += now_ms() - t1;
	gpu_done();
	/* the image keeps the drawn texture for GTK; the surface needs a new one, but only if the view draws again (most
	 * flush once, at their end) */
	c->gpu_fresh = !last;
}

/* the surface's fresh texture, cleared whatever the canvas clip is */
void gpu_fresh_texture(Ctx *c)
{
	double t0 = now_ms();
	gpu_current();
	GrBackendTexture nb = SkSurfaces::GetBackendTexture(c->surface.get(), SkSurfaces::BackendHandleAccess::kDiscardWrite);
	GrGLTextureInfo ni;
	if (nb.isValid() && GrBackendTextures::GetGLTextureInfo(nb, &ni))
		gpu_clear_texture(ni.fID);
	gpu_done();
	c->gpu_fresh = false;
	g_gpu.t_clear += now_ms() - t0;
}

void gpu_view_end()
{
	if (g_gpu.stats && ++g_gpu.views % 120 == 0) {
		fprintf(stderr, "atlskia: GPU stats per view (120 views): surface %.2f ms, submit %.2f ms, hand to GTK %.2f ms, "
		        "fresh texture %.2f ms, %.2f flushes\n", g_gpu.t_surface / 120, g_gpu.t_submit / 120, g_gpu.t_hand / 120,
		        g_gpu.t_clear / 120, g_gpu.fl / 120.0);
		g_gpu.t_surface = g_gpu.t_submit = g_gpu.t_hand = g_gpu.t_clear = 0;
		g_gpu.fl = 0;
	}
}
#else
bool gpu_ready() { return false; }
#endif

void apply_op(SkCanvas *k, const StateOp &op)
{
	switch (op.kind) {
	case StateOp::SAVE: k->save(); break;
	case StateOp::RESTORE: k->restore(); break;
	case StateOp::CONCAT: k->concat(op.m); break;
	case StateOp::SET_MATRIX: k->setMatrix(op.m); break;
	case StateOp::CLIP_RECT: k->clipRect(op.r, op.out ? SkClipOp::kDifference : SkClipOp::kIntersect, true); break;
	case StateOp::CLIP_PATH: k->clipPath(op.path, op.out ? SkClipOp::kDifference : SkClipOp::kIntersect, true); break;
	}
}

/* the canvas, its pixel buffer taken from the pool when the first operation of the view needs it: a view that draws
 * nothing through Skia costs nothing */
SkCanvas *cv(Ctx *c)
{
#ifdef ATL_SKIA_GPU
	if (c->gpu_fresh && c->canvas)
		gpu_fresh_texture(c);
#endif
	if (c->canvas || !c->active)
		return c->canvas;
	if (c->pic) {
		c->prec = std::make_unique<SkPictureRecorder>();
		c->canvas = c->prec->beginRecording(SkRect::MakeWH(c->width, c->height));
		c->dirty = SkIRect::MakeEmpty();
		for (const StateOp &op : c->log)
			apply_op(c->canvas, op);
		return c->canvas;
	}
#ifdef ATL_SKIA_GPU
	if (gpu_ready() && (c->surface = gpu_surface(c->width, c->height)))
		c->gpu = true;
	else
#endif
	{
	c->scratch = scratch_acquire((size_t)c->width * c->height * 4);
	if (!c->scratch.data) {
		c->active = false;
		return nullptr;
	}
	c->surface = SkSurfaces::WrapPixels(SkImageInfo::MakeN32Premul(c->width, c->height), c->scratch.data, (size_t)c->width * 4);
	if (!c->surface) {
		scratch_release(c->scratch);
		c->scratch = {nullptr, 0};
		c->active = false;
		return nullptr;
	}
	}
	c->canvas = c->surface->getCanvas();
	c->dirty = SkIRect::MakeEmpty();
	for (const StateOp &op : c->log)
		apply_op(c->canvas, op);
	c->log.clear();
	c->log_saves.clear();
	c->state.reset();
	return c->canvas;
}

/* the canvas whose matrix, clip and save count are current: the real one once there are pixels */
SkCanvas *st(Ctx *c)
{
	if (c->canvas)
		return c->canvas;
	return c->active ? c->state.get() : nullptr;
}

/* a save/restore/matrix/clip call: on the real canvas, or on the state canvas and into the log */
SkCanvas *state_op(Ctx *c, StateOp op)
{
	/* recording pictures: the op also goes to `state` and the log, for the picture after the next flush */
	bool mirror = c->pic && c->canvas && c->active && c->state;
	if (mirror)
		apply_op(c->state.get(), op);
	else if (c->canvas || !c->active || !c->state)
		return c->canvas;
	if (op.kind == StateOp::SAVE) {
		c->log_saves.push_back(c->log.size());
	} else if (op.kind == StateOp::RESTORE) {
		/* everything since the matching save is undone: drop it from the log instead of replaying it */
		if (!c->log_saves.empty()) {
			c->log.resize(c->log_saves.back());
			c->log_saves.pop_back();
			return mirror ? c->canvas : c->state.get();
		}
	}
	c->log.push_back(std::move(op));
	return mirror ? c->canvas : c->state.get();
}

void mark_dev(Ctx *c, SkIRect r)
{
	if (!r.intersect(SkIRect::MakeWH(c->width, c->height)))
		return;
	c->dirty.join(r);
}

/* bounds (in the current local space) of something about to be drawn, grown by the stroke (as SkStrokeRec inflates it:
 * miter joins up to the miter limit, square caps by sqrt 2) and an AA margin. Whatever lies outside is neither flushed
 * nor wiped, and would show up in the next view that gets the buffer. stroked: drawLine/drawPoints, which stroke
 * whatever the paint's style (FILL is Paint's default). */
void mark(Ctx *c, SkRect b, bool stroked = false)
{
	if (!cv(c))
		return;
	float grow = 2.0f;
	if (stroked || c->paint.getStyle() != SkPaint::kFill_Style) {
		float mult = 1.0f;
		if (c->paint.getStrokeJoin() == SkPaint::kMiter_Join)
			mult = std::max(mult, c->paint.getStrokeMiter());
		if (c->paint.getStrokeCap() == SkPaint::kSquare_Cap)
			mult = std::max(mult, 1.41422f);
		grow += std::max(c->paint.getStrokeWidth(), 1.0f) * 0.5f * mult;
	}
	b.outset(grow, grow);
	if (const SkImageFilter *shadow = c->paint.getImageFilter(); shadow && shadow->canComputeFastBounds())
		b = shadow->computeFastBounds(b);
	SkRect dev = c->canvas->getTotalMatrix().mapRect(b);
	SkIRect r = dev.roundOut();
	r.intersect(c->canvas->getDeviceClipBounds());
	mark_dev(c, r);
}

void mark_dev_rect(Ctx *c, SkRect b)
{
	if (!cv(c))
		return;
	SkIRect r = c->canvas->getTotalMatrix().mapRect(b).roundOut();
	r.outset(2, 2);
	r.intersect(c->canvas->getDeviceClipBounds());
	mark_dev(c, r);
}

void mark_clip(Ctx *c)
{
	if (c->canvas)
		mark_dev(c, c->canvas->getDeviceClipBounds());
}

SkBlendMode blend_from(int idx)
{
	if (idx < 0 || idx > (int)SkBlendMode::kLastMode)
		return SkBlendMode::kSrcOver;
	return (SkBlendMode)idx;
}

SkTileMode tile_from(float t)
{
	switch ((int)t) {
	case 1: return SkTileMode::kMirror;
	case 2: return SkTileMode::kRepeat;
	default: return SkTileMode::kClamp;
	}
}

/* parameter block written by android.atl.SkiaPaint (the layout is shared with it) */
enum { FP_STYLE = 0, FP_STROKE_W, FP_MITER, FP_CAP, FP_JOIN, FP_TEXT_SIZE, FP_AA, FP_TEXT_ALIGN, FP_SH0, FP_SH1, FP_SH2,
       FP_SH3, FP_TILE_X, FP_TILE_Y, FP_HAS_LOCAL, FP_LOCAL /*9*/, FP_CMATRIX = 24 /*20*/, FP_POS = 44 /*32*/,
       FP_SHADOW = 76 /*3*/, FP_LEN = 79 };
enum { IP_COLOR = 0, IP_BLEND, IP_CF_TYPE, IP_CF_COLOR, IP_CF_BLEND, IP_SHADER, IP_NSTOPS, IP_HAS_POS, IP_COLORS = 8 /*32*/,
       IP_SHADOW = 40, IP_LEN };
enum { SHADER_NONE = 0, SHADER_LINEAR, SHADER_RADIAL, SHADER_SWEEP, SHADER_BITMAP };

SkMatrix matrix_from9(const float *v)
{
	return SkMatrix::MakeAll(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8]);
}

sk_sp<SkShader> build_shader(const float *fp, const int *ip, void *texture)
{
	int type = ip[IP_SHADER];
	if (type == SHADER_NONE)
		return nullptr;
	SkMatrix local;
	const SkMatrix *lm = nullptr;
	if (fp[FP_HAS_LOCAL] != 0) {
		local = matrix_from9(fp + FP_LOCAL);
		lm = &local;
	}
	if (type == SHADER_BITMAP) {
		sk_sp<SkImage> img = image_for_texture(texture);
		if (!img)
			return nullptr;
		return img->makeShader(tile_from(fp[FP_TILE_X]), tile_from(fp[FP_TILE_Y]), SkSamplingOptions(SkFilterMode::kLinear), lm);
	}
	int n = ip[IP_NSTOPS];
	if (n < 2 || n > 32)
		return nullptr;
	SkColor4f colors[32];
	float pos[32];
	for (int i = 0; i < n; i++) {
		colors[i] = SkColor4f::FromColor((SkColor)ip[IP_COLORS + i]);
		pos[i] = fp[FP_POS + i];
	}
	SkSpan<const SkColor4f> cs(colors, n);
	SkSpan<const float> ps = ip[IP_HAS_POS] ? SkSpan<const float>(pos, n) : SkSpan<const float>();
	SkTileMode tm = tile_from(fp[FP_TILE_X]);
	SkGradient grad(SkGradient::Colors(cs, ps, tm), SkGradient::Interpolation{});
	if (type == SHADER_LINEAR) {
		SkPoint pts[2] = {{fp[FP_SH0], fp[FP_SH1]}, {fp[FP_SH2], fp[FP_SH3]}};
		return SkShaders::LinearGradient(pts, grad, lm);
	}
	if (type == SHADER_RADIAL)
		return SkShaders::RadialGradient({fp[FP_SH0], fp[FP_SH1]}, fp[FP_SH2], grad, lm);
	if (type == SHADER_SWEEP)
		return SkShaders::SweepGradient({fp[FP_SH0], fp[FP_SH1]}, 0, 360, grad, lm);
	return nullptr;
}

unsigned g_blends = 0; /* paints and colours with a blend mode so far, see atlskia_append_layer */

void apply_paint(Ctx *c, const float *fp, const int *ip, void *texture)
{
	if (blend_from(ip[IP_BLEND]) != SkBlendMode::kSrcOver)
		g_blends++;
	SkPaint &p = c->paint;
	p.reset();
	p.setAntiAlias(fp[FP_AA] != 0);
	SkColor col = (SkColor)ip[IP_COLOR];
	p.setColor(col);
	int style = (int)fp[FP_STYLE];
	p.setStyle(style == 1 ? SkPaint::kStroke_Style : style == 2 ? SkPaint::kStrokeAndFill_Style : SkPaint::kFill_Style);
	p.setStrokeWidth(fp[FP_STROKE_W]);
	p.setStrokeMiter(fp[FP_MITER] > 0 ? fp[FP_MITER] : 4.0f);
	int cap = (int)fp[FP_CAP], join = (int)fp[FP_JOIN];
	p.setStrokeCap(cap == 1 ? SkPaint::kRound_Cap : cap == 2 ? SkPaint::kSquare_Cap : SkPaint::kButt_Cap);
	p.setStrokeJoin(join == 1 ? SkPaint::kRound_Join : join == 2 ? SkPaint::kBevel_Join : SkPaint::kMiter_Join);
	p.setBlendMode(blend_from(ip[IP_BLEND]));
	if (sk_sp<SkShader> sh = build_shader(fp, ip, texture)) {
		/* the shader's colors times the paint's alpha, as Android does */
		p.setShader(sh);
		p.setAlpha(SkColorGetA(col));
	}
	switch (ip[IP_CF_TYPE]) {
	case 1: {
		float m[20];
		memcpy(m, fp + FP_CMATRIX, sizeof m);
		for (int r = 0; r < 4; r++)
			m[r * 5 + 4] /= 255.0f; /* Android's offsets are 0..255, Skia's 0..1 */
		p.setColorFilter(SkColorFilters::Matrix(m));
		break;
	}
	case 2:
		p.setColorFilter(SkColorFilters::Blend((SkColor)ip[IP_CF_COLOR], blend_from(ip[IP_CF_BLEND])));
		break;
	}
	if (fp[FP_SHADOW] > 0) {
		float sigma = fp[FP_SHADOW] * 0.57735f + 0.5f; /* Android's radius */
		p.setImageFilter(SkImageFilters::DropShadow(fp[FP_SHADOW + 1], fp[FP_SHADOW + 2], sigma, sigma, (SkColor)ip[IP_SHADOW], nullptr));
	}
	c->text_size = fp[FP_TEXT_SIZE];
	c->text_align = (int)fp[FP_TEXT_ALIGN];
}

/* text: Skia draws it code point by code point in GTK's font (pango_typeface); code points it lacks (CJK, emoji, symbols)
 * come from fontconfig's best match. Complex scripts that need shaping (Arabic, Indic, Thai...) are drawn by the
 * Java side through GTK/Pango instead (SkiaCanvas.needsShaping). */
struct TextRun {
	sk_sp<SkTypeface> face;
	std::string utf8;
};

sk_sp<SkTypeface> face_for(uint32_t cp)
{
	if (g_typeface && g_typeface->unicharToGlyph((SkUnichar)cp) != 0)
		return g_typeface;
	auto it = g_fallback.find(cp);
	if (it != g_fallback.end())
		return it->second ? it->second : g_typeface;
	sk_sp<SkTypeface> f;
	if (g_fontmgr) {
		const char *bcp47[1] = {nullptr};
		f = g_fontmgr->matchFamilyStyleCharacter(g_family.empty() ? nullptr : g_family.c_str(), SkFontStyle(), bcp47, 0,
		                                          (SkUnichar)cp);
	}
	if (g_fallback.size() > 4096)
		g_fallback.clear();
	g_fallback[cp] = f;
	return f ? f : g_typeface;
}

void append_utf8(std::string &s, uint32_t cp)
{
	if (cp < 0x80) {
		s += (char)cp;
	} else if (cp < 0x800) {
		s += (char)(0xC0 | (cp >> 6));
		s += (char)(0x80 | (cp & 0x3F));
	} else if (cp < 0x10000) {
		s += (char)(0xE0 | (cp >> 12));
		s += (char)(0x80 | ((cp >> 6) & 0x3F));
		s += (char)(0x80 | (cp & 0x3F));
	} else {
		s += (char)(0xF0 | (cp >> 18));
		s += (char)(0x80 | ((cp >> 12) & 0x3F));
		s += (char)(0x80 | ((cp >> 6) & 0x3F));
		s += (char)(0x80 | (cp & 0x3F));
	}
}

void split_runs(const jchar *u, int n, std::vector<TextRun> &runs)
{
	for (int i = 0; i < n;) {
		uint32_t cp = u[i++];
		if (cp >= 0xD800 && cp < 0xDC00 && i < n && u[i] >= 0xDC00 && u[i] < 0xE000)
			cp = 0x10000 + ((cp - 0xD800) << 10) + (u[i++] - 0xDC00);
		/* controls and joiners go with the run before */
		sk_sp<SkTypeface> f = (cp < 0x20 || cp == 0x200B || cp == 0x200C || cp == 0x200D || (cp >= 0xFE00 && cp <= 0xFE0F))
		                          ? (runs.empty() ? g_typeface : runs.back().face)
		                          : face_for(cp);
		if (cp < 0x20 && cp != '\t')
			continue;
		if (runs.empty() || runs.back().face.get() != f.get())
			runs.push_back({f, std::string()});
		append_utf8(runs.back().utf8, cp);
	}
}

SkFont make_font(Ctx *c, sk_sp<SkTypeface> face)
{
	SkFont f(face, c->text_size > 0 ? c->text_size : 14.0f);
	f.setEdging(SkFont::Edging::kAntiAlias);
	f.setSubpixel(true);
	f.setHinting(SkFontHinting::kSlight);
	return f;
}

} /* namespace */

/* ====================================================================================================================
 * 3. JNI: android.atl.SkiaCanvas
 * ==================================================================================================================== */
namespace {

Ctx *C(jlong p) { return (Ctx *)(intptr_t)p; }

jlong n_create(JNIEnv *, jclass)
{
	pthread_once(&g_skia_once, skia_init);
	return (jlong)(intptr_t) new Ctx();
}

void release_surface(Ctx *c)
{
	if (c->canvas) {
		c->surface.reset();
		c->canvas = nullptr;
	}
	c->prec.reset();
	c->pic = false;
#ifdef ATL_SKIA_GPU
	if (c->gpu)
		gpu_view_end();
#endif
	c->gpu = false;
	c->gpu_fresh = false;
	if (c->scratch.data) {
		/* the buffer goes back to the pool zeroed (only the rows this view drew in are dirty) */
		if (!c->dirty.isEmpty() && c->width > 0) {
			for (int y = c->dirty.fTop; y < c->dirty.fBottom && y < c->height; y++)
				memset(c->scratch.data + (size_t)y * c->width * 4 + (size_t)c->dirty.fLeft * 4, 0,
				       (size_t)(c->dirty.fRight - c->dirty.fLeft) * 4);
		}
		scratch_release(c->scratch);
		c->scratch = {nullptr, 0};
	}
	c->dirty = SkIRect::MakeEmpty();
	c->stack.clear();
	c->state.reset();
	c->log.clear();
	c->log_saves.clear();
}

void n_destroy(JNIEnv *, jclass, jlong p)
{
	Ctx *c = C(p);
	if (!c)
		return;
	if (!c->rec)
		release_surface(c);
	delete c;
}

/* ---- pictures: android.graphics.Picture records into an SkPicture and replays it on a canvas ---- */

/* a canvas that records (no pixels): every draw/state call works as on a surface canvas, mark() is harmless */
jlong n_rec_create(JNIEnv *, jclass, jint w, jint h)
{
	pthread_once(&g_skia_once, skia_init);
	if (w < 0 || h < 0)
		return 0;
	Ctx *c = new Ctx();
	c->width = w;
	c->height = h;
	c->rec = std::make_unique<SkPictureRecorder>();
	c->canvas = c->rec->beginRecording(SkRect::MakeWH(w, h));
	c->active = true;
	c->live = false;
	return (jlong)(intptr_t)c;
}

/* ends the recording: the SkPicture (one reference, to be given back with nPicUnref), 0 if there was none */
jlong n_rec_finish(JNIEnv *, jclass, jlong p)
{
	Ctx *c = C(p);
	if (!c || !c->rec || !c->canvas)
		return 0;
	sk_sp<SkPicture> pic = c->rec->finishRecordingAsPicture();
	c->canvas = nullptr;
	c->active = false;
	c->stack.clear();
	return (jlong)(intptr_t)pic.release();
}

void n_pic_ref(JNIEnv *, jclass, jlong pic)
{
	if (pic)
		((SkPicture *)(intptr_t)pic)->ref();
}

void n_pic_unref(JNIEnv *, jclass, jlong pic)
{
	if (pic)
		((SkPicture *)(intptr_t)pic)->unref();
}

void n_draw_picture(JNIEnv *, jclass, jlong p, jlong pic)
{
	Ctx *c = C(p);
	if (!c || !pic || !cv(c))
		return;
	SkPicture *pc = (SkPicture *)(intptr_t)pic;
	c->canvas->drawPicture(pc);
	c->live = true; /* it may hold live references */
	mark_dev_rect(c, pc->cullRect());
}

/* the picture drawn at w x h (scaled from its own size) into a new GdkMemoryTexture, for canvases that are not Skia's;
 * the texture is returned with one reference, 0 on failure */
jlong n_pic_texture(JNIEnv *, jclass, jlong pic, jint w, jint h)
{
	if (!pic || w <= 0 || h <= 0 || (int64_t)w * h > MAX_VIEW_PIXELS || !gtk_ready())
		return 0;
	SkPicture *pc = (SkPicture *)(intptr_t)pic;
	size_t stride = (size_t)w * 4;
	uint8_t *px = (uint8_t *)calloc(1, stride * h);
	if (!px)
		return 0;
	sk_sp<SkSurface> surf = SkSurfaces::WrapPixels(SkImageInfo::MakeN32Premul(w, h), px, stride);
	if (!surf) {
		free(px);
		return 0;
	}
	SkRect cull = pc->cullRect();
	SkCanvas *k = surf->getCanvas();
	if (cull.width() > 0 && cull.height() > 0)
		k->scale(w / cull.width(), h / cull.height());
	k->translate(-cull.fLeft, -cull.fTop);
	k->drawPicture(pc);
	surf.reset();
	void *bytes = gtk.bytes_new_with_free_func(px, stride * h, free, px);
	void *tex = gtk.memory_texture_new(w, h, G_MEMORY_B8G8R8A8_PREMULTIPLIED, bytes, stride);
	gtk.bytes_unref(bytes);
	return (jlong)(intptr_t)tex;
}

/* ---- recordings that can be compared: what differs between two of them, and where, decides which part of the window is
 * drawn again (atlroot.inc rec_diff) ---- */

/* SkRecordedDrawable keeps its record to itself */
template <typename Tag, typename Tag::type M> struct Reach { friend typename Tag::type reach(Tag) { return M; } };
struct RecordOf { typedef sk_sp<SkRecord> SkRecordedDrawable::*type; friend type reach(RecordOf); };
struct ListOf { typedef std::unique_ptr<SkDrawableList> SkRecordedDrawable::*type; friend type reach(ListOf); };
template struct Reach<RecordOf, &SkRecordedDrawable::fRecord>;
template struct Reach<ListOf, &SkRecordedDrawable::fDrawableList>;

const SkRect EVERYWHERE = SkRect::MakeLTRB(-(1 << 20), -(1 << 20), 1 << 20, 1 << 20);
unsigned long g_cull = 0; /* only a part of the window is drawn: what lies outside is left out (its buffer's epoch) */

SkRect both(SkRect a, const SkRect &b) { return a.intersect(b) ? a : SkRect::MakeEmpty(); }

class Recording final : public SkDrawable {
public:
	struct Op { int type; const void *p; int kid; };
	struct Kid { SkDrawable *d; SkMatrix m; bool filtered; }; /* a drawable in it; filtered: below a layer with an image filter */
	std::vector<Op> ops;
	std::vector<SkRect> bounds; /* where each operation has an effect, clipped, in the recording's coordinates */
	std::vector<Kid> kids;
	SkRect own = SkRect::MakeEmpty(); /* what it draws apart from its drawables */

	explicit Recording(sk_sp<SkDrawable> d) : inner(std::move(d))
	{
		SkRecordedDrawable *r = (SkRecordedDrawable *)inner.get();
		rec = (r->*reach(RecordOf())).get();
		list = (r->*reach(ListOf())).get();
		int n = rec->count();
		ops.reserve(n);
		bounds.resize(n);
		std::vector<SkBBoxHierarchy::Metadata> meta(n);
		SkRecordFillBounds(EVERYWHERE, *rec, bounds.data(), meta.data());
		Track t;
		for (int i = 0; i < n; i++) {
			SkRect clip = t.clip; /* a clip changes what is drawn in the clip before it */
			rec->visit(i, [&](const auto &op) { ops.push_back({op.kType, &op, -1}); t.see(op); });
			if (ops[i].type == SkRecords::Restore_Type)
				clip = t.clip;
			SkRect &b = bounds[i];
			if (b.fLeft <= b.fRight && b.fTop <= b.fBottom && !(b.isEmpty() && !meta[i].isDraw))
				b.outset(0.5f, 0.5f); /* a line has no area of its own */
			b = both(b, clip);
			if (ops[i].type == SkRecords::DrawDrawable_Type) {
				const SkRecords::DrawDrawable *op = (const SkRecords::DrawDrawable *)ops[i].p;
				ops[i].kid = (int)kids.size();
				kids.push_back({list->begin()[op->index], op->matrix ? SkMatrix::Concat(t.m, *op->matrix) : t.m, t.filter});
			} else if (meta[i].isDraw) {
				own.join(b);
			}
		}
	}
	const char *getTypeName() const override { return "AtlRecording"; }
	static Recording *of(SkDrawable *d) { return d && d->getTypeName() && !strcmp(d->getTypeName(), "AtlRecording") ? (Recording *)d : nullptr; }

private:
	sk_sp<SkDrawable> inner;
	const SkRecord *rec;
	SkDrawableList *list;

	/* matrix and clip while the operations go by */
	struct Track {
		SkMatrix m = SkMatrix::I();
		SkRect clip = EVERYWHERE;
		bool filter = false;
		std::vector<std::pair<SkRect, bool>> saves;

		void cut(const SkRect &r)
		{
			if (filter) /* what is clipped off there can still show through the filter of the layer */
				return;
			SkRect d = m.mapRect(r);
			d.outset(1, 1);
			clip = both(clip, d);
		}
		template <typename T> void see(const T &) {}
		void see(const SkRecords::Save &) { saves.push_back({clip, filter}); }
		void see(const SkRecords::SaveBehind &) { saves.push_back({clip, filter}); }
		void see(const SkRecords::SaveLayer &op)
		{
			saves.push_back({clip, filter});
			filter |= op.backdrop || op.filters.size() || (op.paint && op.paint->getImageFilter());
		}
		void see(const SkRecords::Restore &op)
		{
			m = op.matrix;
			if (saves.empty())
				return;
			clip = saves.back().first;
			filter = saves.back().second;
			saves.pop_back();
		}
		void see(const SkRecords::SetMatrix &op) { m = op.matrix; }
		void see(const SkRecords::SetM44 &op) { m = op.matrix.asM33(); }
		void see(const SkRecords::Concat &op) { m.preConcat(op.matrix); }
		void see(const SkRecords::Concat44 &op) { m.preConcat(op.matrix.asM33()); }
		void see(const SkRecords::Scale &op) { m.preScale(op.sx, op.sy); }
		void see(const SkRecords::Translate &op) { m.preTranslate(op.dx, op.dy); }
		void see(const SkRecords::ClipRect &op) { if (op.opAA.op() == SkClipOp::kIntersect) cut(op.rect); }
		void see(const SkRecords::ClipRRect &op) { if (op.opAA.op() == SkClipOp::kIntersect) cut(op.rrect.rect()); }
		void see(const SkRecords::ClipPath &op)
		{
			if (op.opAA.op() == SkClipOp::kIntersect && !op.path.isInverseFillType())
				cut(op.path.getBounds());
		}
		void see(const SkRecords::ResetClip &) { clip = EVERYWHERE; }
	};

	SkRect onGetBounds() override { return EVERYWHERE; }

	void onDraw(SkCanvas *k) override
	{
		SkRecords::Draw draw(k, nullptr, list ? list->begin() : nullptr, list ? list->count() : 0);
		SkRect at = g_cull ? k->getLocalClipBounds() : EVERYWHERE;
		for (int i = 0, n = rec->count(); i < n; i++)
			if (!g_cull || SkRect::Intersects(bounds[i], at))
				rec->visit(i, draw);
	}
};

sk_sp<SkDrawable> finish_recording(SkPictureRecorder *r)
{
	sk_sp<SkDrawable> d = r->finishRecordingAsDrawable();
	return d ? sk_make_sp<Recording>(std::move(d)) : nullptr;
}

/* the same effect made anew for every frame, as apps do with gradients and tints */
bool same_effect(const SkFlattenable *a, const SkFlattenable *b)
{
	if (a == b)
		return true;
	if (!a || !b || !a->getTypeName() || !b->getTypeName() || strcmp(a->getTypeName(), b->getTypeName()))
		return false;
	sk_sp<SkData> da = a->serialize(), db = b->serialize();
	return da && db && da->equals(db.get());
}

/* gradients only: comparing an image's bytes costs more than drawing it */
bool is_gradient(const SkShader *s)
{
	if (as_SB(s)->type() == SkShaderBase::ShaderType::kLocalMatrix) {
		sk_sp<SkShader> in = ((const SkLocalMatrixShader *)s)->wrappedShader();
		return in && as_SB(in.get())->type() == SkShaderBase::ShaderType::kGradientBase;
	}
	return as_SB(s)->type() == SkShaderBase::ShaderType::kGradientBase;
}

bool same_paint(const SkPaint &a, const SkPaint &b)
{
	if (a == b)
		return true;
	SkShader *sa = a.getShader(), *sb = b.getShader();
	if (sa != sb && (!sa || !sb || !is_gradient(sa) || !is_gradient(sb)))
		return false;
	SkPaint x = a, y = b;
	for (SkPaint *p : {&x, &y}) {
		p->setShader(nullptr);
		p->setColorFilter(nullptr);
		p->setMaskFilter(nullptr);
		p->setPathEffect(nullptr);
		p->setImageFilter(nullptr);
	}
	return x == y && same_effect(sa, sb) && same_effect(a.getColorFilter(), b.getColorFilter()) &&
	       same_effect(a.getMaskFilter(), b.getMaskFilter()) && same_effect(a.getPathEffect(), b.getPathEffect()) &&
	       same_effect(a.getImageFilter(), b.getImageFilter());
}

bool same_paint(const SkPaint *a, const SkPaint *b) { return a == b || (a && b && same_paint(*a, *b)); }
bool same_rect(const SkRect *a, const SkRect *b) { return a == b || (a && b && *a == *b); }

bool same_text(const SkTextBlob *a, const SkTextBlob *b)
{
	if (a == b)
		return true;
	SkTextBlobRunIterator x(a), y(b);
	static const int per[] = {0, 1, 2, 4}; /* numbers a glyph's position takes, by kind */
	for (; !x.done() && !y.done(); x.next(), y.next()) {
		uint32_t n = x.glyphCount();
		if (n != y.glyphCount() || x.positioning() != y.positioning() || x.offset() != y.offset() || !(x.font() == y.font()) ||
		    memcmp(x.glyphs(), y.glyphs(), n * sizeof(SkGlyphID)) ||
		    memcmp(x.pos(), y.pos(), n * per[x.positioning()] * sizeof(SkScalar)))
			return false;
	}
	return x.done() && y.done();
}

bool same_clip(const SkRecords::ClipOpAndAA &a, const SkRecords::ClipOpAndAA &b) { return a.op() == b.op() && a.aa() == b.aa(); }

/* do two operations draw the same, in the same place? "No" is always safe: their area is drawn again. */
bool same_op(const Recording &a, int i, const Recording &b, int j)
{
	const Recording::Op &x = a.ops[i], &y = b.ops[j];
	if (x.type != y.type)
		return false;
	/* what a save, a move or a clip has an effect on is compared by itself */
	if (x.type >= SkRecords::DrawArc_Type && a.bounds[i] != b.bounds[j])
		return false;
	if (x.p == y.p)
		return true;
#define OP(T) case SkRecords::T##_Type: { const SkRecords::T &p = *(const SkRecords::T *)x.p, &q = *(const SkRecords::T *)y.p; (void)p; (void)q; return
	switch (x.type) {
	OP(NoOp) true; }
	OP(Save) true; }
	OP(ResetClip) true; }
	OP(Restore) p.matrix == q.matrix; }
	OP(SaveLayer) same_rect(p.bounds, q.bounds) && same_paint(p.paint, q.paint) && p.backdrop == q.backdrop && !p.filters.size() &&
	              !q.filters.size() && p.saveLayerFlags == q.saveLayerFlags; }
	OP(SetMatrix) p.matrix == q.matrix; }
	OP(SetM44) p.matrix == q.matrix; }
	OP(Concat) p.matrix == q.matrix; }
	OP(Concat44) p.matrix == q.matrix; }
	OP(Translate) p.dx == q.dx && p.dy == q.dy; }
	OP(Scale) p.sx == q.sx && p.sy == q.sy; }
	OP(ClipRect) p.rect == q.rect && same_clip(p.opAA, q.opAA); }
	OP(ClipRRect) p.rrect == q.rrect && same_clip(p.opAA, q.opAA); }
	OP(ClipPath) p.path == q.path && same_clip(p.opAA, q.opAA); }
	OP(DrawArc) p.oval == q.oval && p.startAngle == q.startAngle && p.sweepAngle == q.sweepAngle && p.useCenter == q.useCenter &&
	            same_paint(p.paint, q.paint); }
	OP(DrawDRRect) p.outer == q.outer && p.inner == q.inner && same_paint(p.paint, q.paint); }
	OP(DrawDrawable) a.kids[x.kid].d == b.kids[y.kid].d && a.kids[x.kid].m == b.kids[y.kid].m; }
	OP(DrawImage) p.image->uniqueID() == q.image->uniqueID() && p.left == q.left && p.top == q.top && p.sampling == q.sampling &&
	              same_paint(p.paint, q.paint); }
	OP(DrawImageRect) p.image->uniqueID() == q.image->uniqueID() && p.src == q.src && p.dst == q.dst && p.sampling == q.sampling &&
	                  p.constraint == q.constraint && same_paint(p.paint, q.paint); }
	OP(DrawOval) p.oval == q.oval && same_paint(p.paint, q.paint); }
	OP(DrawPaint) same_paint(p.paint, q.paint); }
	OP(DrawPath) p.path == q.path && same_paint(p.paint, q.paint); }
	OP(DrawPicture) p.picture == q.picture && p.matrix == q.matrix && same_paint(p.paint, q.paint); }
	OP(DrawPoints) p.mode == q.mode && p.count == q.count && !memcmp(p.pts.data(), q.pts.data(), p.count * sizeof(SkPoint)) &&
	               same_paint(p.paint, q.paint); }
	OP(DrawRRect) p.rrect == q.rrect && same_paint(p.paint, q.paint); }
	OP(DrawRect) p.rect == q.rect && same_paint(p.paint, q.paint); }
	OP(DrawTextBlob) p.x == q.x && p.y == q.y && same_paint(p.paint, q.paint) && same_text(p.blob.get(), q.blob.get()); }
	default: return false;
	}
#undef OP
}

/* ---- render nodes: android.graphics.RenderNode, which Jetpack Compose records each graphics layer into ----
 * With ATL_SKIA=1 a node records its content with Skia, into a drawable that keeps its child nodes as live references
 * (as Android's HWUI does): a child that only moves, scales or fades is drawn with its new properties without its
 * parent being recorded again. The node's properties (position, transform, alpha, clip, outline, elevation) are applied
 * when it is drawn, in AOSP's order: transform, shadow, alpha layer, clip to bounds, clip to outline, content. */
enum { NP_LEFT, NP_TOP, NP_W, NP_H, NP_TX, NP_TY, NP_SX, NP_SY, NP_ROT, NP_PX, NP_PY, NP_ALPHA, NP_Z, NP_DENSITY,
	NP_CL, NP_CT, NP_CR, NP_CB, NP_OL, NP_OT, NP_OR, NP_OB, NP_ORAD, NP_OALPHA, NP_LEN };
enum { NF_CLIP = 1, NF_CLIP_OUTLINE = 2, NF_OUTLINE_RRECT = 4, NF_OUTLINE_PATH = 8, NF_SHADOW = 16 };

/* the node's layer reaches under a hardware video's hole in the window being drawn (atlroot.inc) */
bool over_video_hole(const SkIRect &dev);

class AtlNode final : public SkDrawable {
public:
	float f[NP_LEN] = {};
	int flags = 0;
	SkColor ambient = SK_ColorBLACK, spot = SK_ColorBLACK;
	SkPath outline_path;
	sk_sp<SkDrawable> content;
	std::optional<SkPaint> layer; /* RenderNode.setUseCompositingLayer: alpha, blend mode, colour filter */

	/* what the window's buffer shows of it (atlroot.inc node_diff): valid while `epoch` is the buffer's */
	struct Shown {
		float f[NP_LEN];
		int flags;
		SkColor ambient, spot;
		SkPath outline_path;
		sk_sp<SkDrawable> content;
		std::optional<SkPaint> layer;
	} shown;
	unsigned long epoch = 0, walk = 0;
	SkRect dev = SkRect::MakeEmpty(), old = SkRect::MakeEmpty(); /* its area in the window, now and in the last frame */

	const char *getTypeName() const override { return "AtlNode"; }
	static AtlNode *of(SkDrawable *d) { return d->getTypeName() && !strcmp(d->getTypeName(), "AtlNode") ? (AtlNode *)d : nullptr; }

	void keep() { memcpy(shown.f, f, sizeof f); shown.flags = flags; shown.ambient = ambient; shown.spot = spot;
		shown.outline_path = outline_path; shown.content = content; shown.layer = layer; }
	bool same_props() const
	{
		return !memcmp(shown.f, f, sizeof f) && shown.flags == flags && shown.ambient == ambient && shown.spot == spot &&
		       shown.outline_path == outline_path && !shown.content == !content &&
		       same_paint(shown.layer ? &*shown.layer : nullptr, layer ? &*layer : nullptr);
	}
	SkMatrix matrix() const
	{
		SkMatrix m = SkMatrix::Translate(f[NP_LEFT] + f[NP_TX], f[NP_TOP] + f[NP_TY]);
		if (f[NP_ROT] != 0 || f[NP_SX] != 1 || f[NP_SY] != 1) {
			m.preTranslate(f[NP_PX], f[NP_PY]);
			m.preRotate(f[NP_ROT]);
			m.preScale(f[NP_SX], f[NP_SY]);
			m.preTranslate(-f[NP_PX], -f[NP_PY]);
		}
		return m;
	}
	/* what its content is cut to, in its own coordinates */
	SkRect cut() const
	{
		SkRect c = EVERYWHERE;
		if (flags & NF_CLIP)
			c = both(c, SkRect::MakeLTRB(f[NP_CL], f[NP_CT], f[NP_CR], f[NP_CB]));
		SkPath ol;
		if ((flags & NF_CLIP_OUTLINE) && outline(&ol))
			c = both(c, ol.getBounds());
		return c;
	}

	AtlNode() { f[NP_SX] = f[NP_SY] = f[NP_ALPHA] = f[NP_DENSITY] = 1; }

	bool outline(SkPath *out) const
	{
		if (flags & NF_OUTLINE_PATH) {
			*out = outline_path;
			return true;
		}
		if (flags & NF_OUTLINE_RRECT) {
			SkRect r = SkRect::MakeLTRB(f[NP_OL], f[NP_OT], f[NP_OR], f[NP_OB]);
			*out = SkPath::RRect(SkRRect::MakeRectXY(r, f[NP_ORAD], f[NP_ORAD]));
			return true;
		}
		return false;
	}

private:
	/* not used for culling (SkCanvas does not quick-reject drawables): large, but finite under any matrix */
	SkRect onGetBounds() override { return SkRect::MakeLTRB(-(1 << 20), -(1 << 20), 1 << 20, 1 << 20); }

	void onDraw(SkCanvas *k) override
	{
		float alpha = f[NP_ALPHA];
		if (!content || !(alpha > 0))
			return;
		if (g_cull && epoch == g_cull && !SkRect::Intersects(dev.makeOutset(2, 2), SkRect::Make(k->getDeviceClipBounds())))
			return;
		k->translate(f[NP_LEFT] + f[NP_TX], f[NP_TOP] + f[NP_TY]);
		if (f[NP_ROT] != 0 || f[NP_SX] != 1 || f[NP_SY] != 1) {
			k->translate(f[NP_PX], f[NP_PY]);
			k->rotate(f[NP_ROT]);
			k->scale(f[NP_SX], f[NP_SY]);
			k->translate(-f[NP_PX], -f[NP_PY]);
		}
		SkPath ol;
		if ((flags & NF_SHADOW) && f[NP_Z] > 0 && outline(&ol) && !ol.isEmpty())
			shadow(k, ol, alpha * f[NP_OALPHA]);
		SkRect b = SkRect::MakeWH(f[NP_W], f[NP_H]);
		/* what the content blends with (a mask of a fading edge: DST_IN) is only the layer, as big as the node. A video
		 * view's mark must reach the window itself, so there the content is drawn as without a layer. */
		if (layer && !over_video_hole(k->getTotalMatrix().mapRect(b).roundOut())) {
			SkPaint p = *layer;
			p.setAlphaf(p.getAlphaf() * alpha);
			k->clipRect(b, true);
			k->saveLayer(&b, &p);
		} else if (alpha < 1) {
			k->saveLayerAlphaf((flags & NF_CLIP) ? &b : nullptr, alpha);
		}
		if (flags & NF_CLIP)
			k->clipRect(SkRect::MakeLTRB(f[NP_CL], f[NP_CT], f[NP_CR], f[NP_CB]), true);
		if ((flags & NF_CLIP_OUTLINE) && (ol.isEmpty() ? outline(&ol) : true))
			k->clipPath(ol, true);
		content->draw(k);
	}

	/* the elevation shadow as HWUI draws it: AOSP's light (light_y 0dp, light_z 500dp, light_radius 800dp, centred on
	 * the surface's width) and shadow alphas (ambient 0.039, spot 0.19) times the node's and the outline's alpha */
	void shadow(SkCanvas *k, const SkPath &path, float caster_alpha)
	{
		if (!(caster_alpha > 0))
			return;
		float d = f[NP_DENSITY] > 0 ? f[NP_DENSITY] : 1;
		SkISize base = k->getBaseLayerSize();
		SkPoint3 light = SkPoint3::Make(base.width() / 2.0f, 0, 500 * d);
		auto mul = [](SkColor c, float a) {
			return SkColorSetA(c, (U8CPU)std::clamp(SkColorGetA(c) * a, 0.0f, 255.0f));
		};
		SkColor amb = mul(ambient, 0.039f * caster_alpha), sp = mul(spot, 0.19f * caster_alpha);
		uint32_t fl = caster_alpha < 1 ? SkShadowFlags::kTransparentOccluder_ShadowFlag : SkShadowFlags::kNone_ShadowFlag;
		SkShadowUtils::DrawShadow(k, path, SkPoint3::Make(0, 0, f[NP_Z]), light, 800 * d, amb, sp, fl);
	}
};

AtlNode *N(jlong n) { return (AtlNode *)(intptr_t)n; }

jlong n_node_create(JNIEnv *, jclass)
{
	pthread_once(&g_skia_once, skia_init);
	return (jlong)(intptr_t)new AtlNode();
}

void n_node_unref(JNIEnv *, jclass, jlong n)
{
	if (n)
		N(n)->unref();
}

/* the node's properties: fp NP_*, ip {flags, ambient colour, spot colour}, the outline's GskPath for a path outline */
void n_node_props(JNIEnv *env, jclass, jlong n, jfloatArray fa, jintArray ia, jlong gsk_path, jint fill_rule)
{
	AtlNode *node = N(n);
	if (!node || env->GetArrayLength(fa) < NP_LEN || env->GetArrayLength(ia) < 3)
		return;
	g_live_gen++;
	env->GetFloatArrayRegion(fa, 0, NP_LEN, node->f);
	jint ip[3];
	env->GetIntArrayRegion(ia, 0, 3, ip);
	node->flags = ip[0];
	node->ambient = (SkColor)ip[1];
	node->spot = (SkColor)ip[2];
	node->outline_path.reset();
	if ((node->flags & NF_OUTLINE_PATH) && !skpath_from_gsk((void *)(intptr_t)gsk_path, fill_rule, &node->outline_path))
		node->flags &= ~(NF_OUTLINE_PATH | NF_CLIP_OUTLINE | NF_SHADOW);
}

/* a layer's paint, packed by SkiaPaint: only its alpha, blend mode and colour filter count */
void layer_paint(SkPaint *out, const float *fp, const int *ip)
{
	Ctx c;
	apply_paint(&c, fp, ip, nullptr);
	out->setAlpha(c.paint.getAlpha());
	out->setBlendMode(c.paint.getBlendMode_or(SkBlendMode::kSrcOver));
	out->setColorFilter(c.paint.refColorFilter());
}

/* the node gets a layer (fp and ip: its paint, or null) or none */
void n_node_layer(JNIEnv *env, jclass, jlong n, jboolean on, jfloatArray fpa, jintArray ipa)
{
	AtlNode *node = N(n);
	if (!node || (!on && !node->layer))
		return;
	g_live_gen++;
	node->layer.reset();
	if (!on)
		return;
	node->layer.emplace();
	if (!fpa || !ipa || env->GetArrayLength(fpa) < FP_LEN || env->GetArrayLength(ipa) < IP_LEN)
		return;
	float fp[FP_LEN];
	int ip[IP_LEN];
	env->GetFloatArrayRegion(fpa, 0, FP_LEN, fp);
	env->GetIntArrayRegion(ipa, 0, IP_LEN, ip);
	layer_paint(&*node->layer, fp, ip);
}

/* ends a node's recording (a canvas from nRecCreate): its content is the drawable; the recording canvas is done */
void n_node_end(JNIEnv *, jclass, jlong p, jlong n)
{
	Ctx *c = C(p);
	AtlNode *node = N(n);
	if (!c || !c->rec || !c->canvas || !node)
		return;
	node->content = finish_recording(c->rec.get());
	g_live_gen++;
	c->canvas = nullptr;
	c->active = false;
	c->stack.clear();
}

void n_node_discard(JNIEnv *, jclass, jlong n)
{
	if (n) {
		N(n)->content.reset();
		g_live_gen++;
	}
}

/* ---- video views in recordings. A view that Compose embeds (AndroidView: a player's TextureView or SurfaceView) is
 * drawn into its layer's RenderNode, a Skia recording, which cannot hold the view's GTK widget: the widget that cuts the
 * hole for the hardware video plane never reached the window, and the app's background covered the video. Java marks
 * such a view in the recording (SkiaCanvas.atlMarkVideo); when the recording is drawn, the mark asks ATL whether the
 * view's video plays in a hole now and, if so, clears its area there, in the drawing order (what is drawn above it
 * stays). Without a hole the view's frames are textures (software-decoded video, OpenGL): the mark draws the current one.
 * An app that draws hardware video itself has both: a hole, and above it its frame, see-through where the video is.
 * ATL also hands the window's drawing those holes (atlskia_root_video_holes), so the window keeps its alpha and
 * GTK clears below it. */
int (*g_video_hole_fn)(void *view_widget) = nullptr; /* android_view_SurfaceView.c atl_video_view_hole, main thread */

EXPORT void atlskia_set_video_hole_fn(int (*fn)(void *))
{
	g_video_hole_fn = fn;
}

void *(*g_video_frame_fn)(void *view_widget, int *flip) = nullptr; /* the same, atl_video_view_frame */

EXPORT void atlskia_set_video_frame_fn(void *(*fn)(void *, int *))
{
	g_video_frame_fn = fn;
}

/* ---- the image of a texture that is drawn onto `k` now ---- */
sk_sp<SkImage> image_to_draw(SkCanvas *k, void *texture)
{
#ifdef ATL_SKIA_GPU
	/* a frame an app drew with OpenGL (TextureView, GLSurfaceView): already a texture of GTK's contexts, sampled as it is.
	 * Before, each was read back from the GPU and uploaded again, every frame. libandroid's egl.c sets its GL name. */
	GrRecordingContext *gr = k->recordingContext(); /* none: the CPU draws, or this is a recording */
	if (gr && gr == g_gpu.gr.get() && texture && gtk.object_get_data) {
		GrGLTextureInfo ti;
		ti.fTarget = 0x0DE1 /* GL_TEXTURE_2D */;
		ti.fID = (unsigned)(uintptr_t)gtk.object_get_data(texture, "atl-gl-texture");
		ti.fFormat = 0x8058 /* GL_RGBA8 */;
		if (ti.fID) {
			GrBackendTexture bt = GrBackendTextures::MakeGL(gtk.texture_get_width(texture), gtk.texture_get_height(texture),
			                                                skgpu::Mipmapped::kNo, ti);
			if (sk_sp<SkImage> img = SkImages::BorrowTextureFrom(gr, bt, kTopLeft_GrSurfaceOrigin, kRGBA_8888_SkColorType,
			                                                     kPremul_SkAlphaType, nullptr)) {
				g_borrowed.push_back(gtk.object_ref(texture));
				return img;
			}
		}
	}
#endif
	return image_for_texture(texture);
}

class VideoMark final : public SkDrawable {
public:
	VideoMark(void *widget, float w, float h) : widget(widget), w(w), h(h) {}

private:
	void *widget; /* the view's widget, only compared by ATL (the view may be gone) */
	float w, h;

	SkRect onGetBounds() override { return SkRect::MakeWH(w, h); }

	void onDraw(SkCanvas *k) override
	{
		int hole = g_video_hole_fn ? g_video_hole_fn(widget) : 0;
		if (hole) {
			SkPaint p;
			p.setBlendMode(SkBlendMode::kClear);
			k->drawRect(SkRect::MakeWH(w, h), p);
		}
		if (hole != 1) /* 2: what the app draws on the video goes above the hole */
			draw_frame(k);
	}

	void draw_frame(SkCanvas *k)
	{
		int flip = 0;
		void *texture = g_video_frame_fn ? g_video_frame_fn(widget, &flip) : nullptr;
		sk_sp<SkImage> img = image_to_draw(k, texture);
		if (!img)
			return;
		SkAutoCanvasRestore restore(k, true);
		if (flip) { /* OpenGL's rows are bottom-up */
			k->translate(0, h);
			k->scale(1, -1);
		}
		k->drawImageRect(img, SkRect::MakeWH(w, h), SkSamplingOptions(SkFilterMode::kLinear));
	}
};

void n_mark_video(JNIEnv *, jclass, jlong p, jfloat w, jfloat h, jlong widget)
{
	Ctx *c = C(p);
	if (!c || !widget || !(w > 0) || !(h > 0) || !cv(c))
		return;
	sk_sp<VideoMark> m = sk_make_sp<VideoMark>((void *)(intptr_t)widget, w, h);
	c->canvas->drawDrawable(m.get());
	c->live = g_live_video = true;
	mark_clip(c);
}

/* draws a node on a canvas: on a view's surface it is drawn now, in a recording it is kept as a live reference */
void n_draw_node(JNIEnv *, jclass, jlong p, jlong n)
{
	Ctx *c = C(p);
	if (!c || !n || !cv(c))
		return;
	c->canvas->drawDrawable(N(n));
	c->live = true;
	mark_clip(c);
}

/* a node's content (without its own properties) at w x h in a new GdkMemoryTexture, for a GSK canvas that draws it;
 * one reference, 0 on failure */
jlong n_node_texture(JNIEnv *, jclass, jlong n, jint w, jint h)
{
	AtlNode *node = N(n);
	if (!node || !node->content || w <= 0 || h <= 0 || (int64_t)w * h > MAX_VIEW_PIXELS || !gtk_ready())
		return 0;
	size_t stride = (size_t)w * 4;
	uint8_t *px = (uint8_t *)calloc(1, stride * h);
	if (!px)
		return 0;
	sk_sp<SkSurface> surf = SkSurfaces::WrapPixels(SkImageInfo::MakeN32Premul(w, h), px, stride);
	if (!surf) {
		free(px);
		return 0;
	}
	node->content->draw(surf->getCanvas());
	surf.reset();
	void *bytes = gtk.bytes_new_with_free_func(px, stride * h, free, px);
	void *tex = gtk.memory_texture_new(w, h, G_MEMORY_B8G8R8A8_PREMULTIPLIED, bytes, stride);
	gtk.bytes_unref(bytes);
	return (jlong)(intptr_t)tex;
}

/* start drawing a view of w x h: the clip is the view, the matrix identity */
jboolean n_begin(JNIEnv *, jclass, jlong p, jint w, jint h)
{
	Ctx *c = C(p);
	/* a buffer is the whole view: a view much larger than the screen (the content of a scroll view) would take tens of
	 * MB, so it draws with GSK (false: the caller uses its GskCanvas) */
	bool pic = g_root_depth > 0; /* a picture has no buffer: any size */
	if (!c || w <= 0 || h <= 0 || (!pic && (int64_t)w * h > MAX_VIEW_PIXELS))
		return JNI_FALSE;
	release_surface(c);
	c->pic = pic;
	c->width = w;
	c->height = h;
	c->state = std::make_unique<SkCanvas>(w, h);
	c->active = true;
	c->live = false;
	return JNI_TRUE;
}

/* GTK on the CPU (its cairo renderer) copies every texture into a new cairo surface each frame: 8 MB for a 1080p view,
 * which glibc's defaults on 32-bit mmap and munmap every frame (page faults, zeroing). Then blocks up to 16 MB (glibc's
 * limit on 32-bit) come from the heap, and up to 10 MB free at its top is kept for the next frame: a full-screen Skia
 * view on the harness went from 42 to 48 fps for 8 MB more. Decided at the first flush, from the renderer GTK actually
 * uses (it falls back to cairo by itself when GL does not work, whatever the environment says); only in Skia apps (this
 * library loads only with ATL_SKIA=1). ATL_SKIA_MALLOC=0 keeps glibc's defaults, =1 tunes on any renderer. */
void tune_malloc_once()
{
	static bool done = false;
	if (done)
		return;
	const char *m = getenv("ATL_SKIA_MALLOC");
	bool cpu = false;
	if (!m) {
		void *(*tops)(void) = (void *(*)(void))dlsym(RTLD_DEFAULT, "gtk_window_list_toplevels");
		void *(*renderer)(void *) = (void *(*)(void *))dlsym(RTLD_DEFAULT, "gtk_native_get_renderer");
		const char *(*tname)(void *) = (const char *(*)(void *))dlsym(RTLD_DEFAULT, "g_type_name_from_instance");
		void (*lfree)(void *) = (void (*)(void *))dlsym(RTLD_DEFAULT, "g_list_free");
		if (!tops || !renderer || !tname || !lfree) {
			done = true;
			return;
		}
		struct GL { void *data; GL *next, *prev; } *l = (GL *)tops();
		bool known = false;
		for (GL *i = l; i; i = i->next) {
			void *r = renderer(i->data); /* null until the window is realized */
			if (!r)
				continue;
			const char *n = tname(r);
			known = true;
			cpu = n && !strcmp(n, "GskCairoRenderer");
			break;
		}
		lfree(l);
		if (!known)
			return; /* no realized window yet: ask again at the next flush */
	}
	done = true;
	if (m ? strcmp(m, "0") != 0 : cpu) {
		mallopt(M_MMAP_THRESHOLD, 16 << 20);
		mallopt(M_TRIM_THRESHOLD, 10 << 20);
	}
}

/* append what was drawn since the last flush to the GTK snapshot as one texture, and wipe it from the buffer. Layers
 * that are still open stay open (their pixels are not in the base yet; the Java side flushes only at points where it
 * must keep draw order). */
#include "atlroot.inc"

/* a child of an embedded view group as GTK draws it (View.atl_record_child) into a recording; takes the reference */
void n_draw_gtk_node(JNIEnv *, jclass, jlong p, jlong node)
{
	Ctx *c = C(p);
	if (!node || !gsk_ready())
		return;
	if (c && c->rec && cv(c)) {
		Frame f;
		f.k = c->canvas;
		f.scale = 1;
		f.record = true;
		draw_node(f, (P)(intptr_t)node);
		if (f.pictures)
			c->live = true; /* a view's picture may hold live references */
		mark_clip(c);
	}
	gsk.node_unref((P)(intptr_t)node);
}

void flush_view(Ctx *c, jlong snapshot, bool last);

void n_flush(JNIEnv *, jclass, jlong p, jlong snapshot)
{
	flush_view(C(p), snapshot, false);
}

void flush_view(Ctx *c, jlong snapshot, bool last)
{
	if (!c || !c->canvas || c->dirty.isEmpty() || !snapshot || !gtk_ready())
		return;
	if (c->pic) {
		/* a layer still open stays in this picture: its content is drawn at its restore */
		for (const Layer &l : c->stack)
			if (l.layer)
				return;
		SkIRect d = c->dirty;
		/* not as an SkPicture: that copies every layer below (Compose: the whole screen) into new pictures, each frame */
		sk_sp<SkDrawable> pic = finish_recording(c->prec.get());
		c->canvas = nullptr;
		c->prec.reset();
		c->dirty = SkIRect::MakeEmpty();
		if (pic && d.intersect(SkIRect::MakeWH(c->width, c->height)))
			append_picture(c, (void *)(intptr_t)snapshot, pic, d);
		return;
	}
#ifdef ATL_SKIA_GPU
	if (c->gpu) {
		gpu_flush(c, (void *)(intptr_t)snapshot, last);
		return;
	}
#endif
	tune_malloc_once();
	SkIRect d = c->dirty;
	size_t stride = (size_t)c->width * 4, row = (size_t)d.width() * 4;
	TexBuf *tb = new TexBuf(texbuf_acquire(row * d.height()));
	if (!tb->data) {
		delete tb;
		return;
	}
	uint8_t *copy = tb->data;
	if (row == stride) /* full-width rows: one copy */
		memcpy(copy, c->scratch.data + (size_t)d.fTop * stride, row * d.height());
	else
		for (int y = 0; y < d.height(); y++)
			memcpy(copy + y * row, c->scratch.data + (size_t)(d.fTop + y) * stride + (size_t)d.fLeft * 4, row);
	void *bytes = gtk.bytes_new_with_free_func(copy, row * d.height(), texbuf_release, tb);
	void *tex = gtk.memory_texture_new(d.width(), d.height(), G_MEMORY_B8G8R8A8_PREMULTIPLIED, bytes, row);
	gtk.bytes_unref(bytes);
	GRect r = {(float)d.fLeft, (float)d.fTop, (float)d.width(), (float)d.height()};
	gtk.snapshot_append_texture((void *)(intptr_t)snapshot, tex, &r);
	gtk.object_unref(tex);
	if (row == stride)
		memset(c->scratch.data + (size_t)d.fTop * stride, 0, row * d.height());
	else
		for (int y = d.fTop; y < d.fBottom; y++)
			memset(c->scratch.data + (size_t)y * stride + (size_t)d.fLeft * 4, 0, row);
	c->dirty = SkIRect::MakeEmpty();
}

void n_restore(JNIEnv *, jclass, jlong p);

void n_end(JNIEnv *env, jclass k, jlong p, jlong snapshot)
{
	Ctx *c = C(p);
	if (!c)
		return;
	if (c->canvas) {
		/* layers and saves left open by the app are closed (AOSP does the same at the end of a draw); a layer
		 * composites into the base on restore, so n_restore marks it dirty */
		while (c->canvas->getSaveCount() > 1)
			n_restore(env, k, p);
		flush_view(c, snapshot, true);
	}
	release_surface(c);
	c->active = false;
}

jboolean n_active(JNIEnv *, jclass, jlong p)
{
	Ctx *c = C(p);
	return c && c->active ? JNI_TRUE : JNI_FALSE;
}

jboolean n_pending(JNIEnv *, jclass, jlong p)
{
	Ctx *c = C(p);
	return c && c->canvas && !c->dirty.isEmpty() ? JNI_TRUE : JNI_FALSE;
}

/* the pixels drawn so far (device px, premultiplied ARGB ints): used by the self tests, and handy when debugging */
void n_read_pixels(JNIEnv *env, jclass, jlong p, jintArray out)
{
	Ctx *c = C(p);
	if (!c || c->pic || !cv(c))
		return;
	jsize n = std::min<jsize>(env->GetArrayLength(out), c->width * c->height);
	if (c->gpu) {
		std::vector<uint32_t> px((size_t)c->width * c->height);
		c->surface->readPixels(SkImageInfo::MakeN32Premul(c->width, c->height), px.data(), (size_t)c->width * 4, 0, 0);
		env->SetIntArrayRegion(out, 0, n, (const jint *)px.data());
		return;
	}
	env->SetIntArrayRegion(out, 0, n, (const jint *)c->scratch.data);
}

void n_paint(JNIEnv *env, jclass, jlong p, jfloatArray fpa, jintArray ipa, jlong tex)
{
	Ctx *c = C(p);
	if (!c)
		return;
	float fp[FP_LEN];
	int ip[IP_LEN];
	env->GetFloatArrayRegion(fpa, 0, FP_LEN, fp);
	env->GetIntArrayRegion(ipa, 0, IP_LEN, ip);
	apply_paint(c, fp, ip, (void *)(intptr_t)tex);
}

jint n_save(JNIEnv *, jclass, jlong p)
{
	Ctx *c = C(p);
	SkCanvas *k = c ? state_op(c, {StateOp::SAVE}) : nullptr;
	if (!k)
		return 1;
	int n = k->save();
	c->stack.push_back({false, SkIRect::MakeEmpty()});
	return n;
}

jint n_save_layer(JNIEnv *, jclass, jlong p, jboolean has_bounds, jfloat l, jfloat t, jfloat r, jfloat b, jboolean use_paint, jint alpha)
{
	Ctx *c = C(p);
	if (!c || !cv(c))
		return 1;
	SkRect bounds = SkRect::MakeLTRB(l, t, r, b);
	SkPaint lp;
	if (use_paint) {
		lp.setBlendMode(c->paint.getBlendMode_or(SkBlendMode::kSrcOver));
		lp.setColorFilter(c->paint.refColorFilter());
		lp.setAlpha(alpha >= 0 ? alpha : c->paint.getAlpha());
	} else if (alpha >= 0) {
		lp.setAlpha(alpha);
	}
	/* the device area the restore composites onto: the bounds mapped, or without bounds the clip (already device) */
	SkIRect idev = has_bounds ? c->canvas->getTotalMatrix().mapRect(bounds).roundOut() : c->canvas->getDeviceClipBounds();
	idev.intersect(c->canvas->getDeviceClipBounds());
	SkCanvas::SaveLayerRec rec(has_bounds ? &bounds : nullptr, &lp, 0);
	if (c->pic)
		state_op(c, {StateOp::SAVE}); /* the layer is a save for the state kept between pictures */
	int n = c->canvas->saveLayer(rec);
	c->stack.push_back({true, idev});
	return n;
}

void n_restore(JNIEnv *, jclass, jlong p)
{
	Ctx *c = C(p);
	SkCanvas *k = c ? st(c) : nullptr;
	if (!k || k->getSaveCount() <= 1)
		return;
	Layer top = c->stack.empty() ? Layer{false, SkIRect::MakeEmpty()} : c->stack.back();
	if (!c->stack.empty())
		c->stack.pop_back();
	state_op(c, {StateOp::RESTORE});
#ifdef ATL_SKIA_GPU
	if (top.layer && c->gpu_fresh) /* the layer composites into the base, which went to GTK at a flush */
		gpu_fresh_texture(c);
#endif
	k->restore();
	if (top.layer)
		mark_dev(c, top.dev);
}

jint n_save_count(JNIEnv *, jclass, jlong p)
{
	Ctx *c = C(p);
	SkCanvas *k = c ? st(c) : nullptr;
	return k ? k->getSaveCount() : 1;
}

void n_restore_to_count(JNIEnv *env, jclass k, jlong p, jint count)
{
	Ctx *c = C(p);
	if (!c || !st(c))
		return;
	if (count < 1)
		count = 1;
	while (st(c)->getSaveCount() > count)
		n_restore(env, k, p);
}

void concat(Ctx *c, const SkMatrix &m)
{
	if (SkCanvas *k = c ? state_op(c, {StateOp::CONCAT, m}) : nullptr)
		k->concat(m);
}

void n_translate(JNIEnv *, jclass, jlong p, jfloat x, jfloat y) { concat(C(p), SkMatrix::Translate(x, y)); }
void n_scale(JNIEnv *, jclass, jlong p, jfloat x, jfloat y) { concat(C(p), SkMatrix::Scale(x, y)); }
void n_rotate(JNIEnv *, jclass, jlong p, jfloat d) { concat(C(p), SkMatrix::RotateDeg(d)); }

void n_concat(JNIEnv *env, jclass, jlong p, jfloatArray a)
{
	float v[9];
	env->GetFloatArrayRegion(a, 0, 9, v);
	concat(C(p), matrix_from9(v));
}

void n_set_matrix(JNIEnv *env, jclass, jlong p, jfloatArray a)
{
	Ctx *c = C(p);
	float v[9];
	env->GetFloatArrayRegion(a, 0, 9, v);
	SkMatrix m = matrix_from9(v);
	if (SkCanvas *k = c ? state_op(c, {StateOp::SET_MATRIX, m}) : nullptr)
		k->setMatrix(m);
}

void n_get_matrix(JNIEnv *env, jclass, jlong p, jfloatArray a)
{
	Ctx *c = C(p);
	float v[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
	if (SkCanvas *k = c ? st(c) : nullptr)
		k->getTotalMatrix().get9(v);
	env->SetFloatArrayRegion(a, 0, 9, v);
}

jboolean n_clip_rect(JNIEnv *, jclass, jlong p, jfloat l, jfloat t, jfloat r, jfloat b, jboolean out)
{
	Ctx *c = C(p);
	SkRect rc = SkRect::MakeLTRB(l, t, r, b);
	StateOp op = {StateOp::CLIP_RECT, SkMatrix(), rc, SkPath(), (bool)out};
	SkCanvas *k = c ? state_op(c, std::move(op)) : nullptr;
	if (!k)
		return JNI_TRUE;
	k->clipRect(rc, out ? SkClipOp::kDifference : SkClipOp::kIntersect, true);
	return k->isClipEmpty() ? JNI_FALSE : JNI_TRUE;
}

jboolean n_clip_path(JNIEnv *, jclass, jlong p, jlong gsk_path, jint fill_rule, jboolean out)
{
	Ctx *c = C(p);
	SkPath path;
	if (!c || !st(c) || !skpath_from_gsk((void *)(intptr_t)gsk_path, fill_rule, &path))
		return JNI_TRUE;
	SkCanvas *k = state_op(c, {StateOp::CLIP_PATH, SkMatrix(), SkRect(), path, (bool)out});
	k->clipPath(path, out ? SkClipOp::kDifference : SkClipOp::kIntersect, true);
	return k->isClipEmpty() ? JNI_FALSE : JNI_TRUE;
}

jboolean n_clip_bounds(JNIEnv *env, jclass, jlong p, jfloatArray out)
{
	Ctx *c = C(p);
	SkCanvas *k = c ? st(c) : nullptr;
	if (!k)
		return JNI_FALSE;
	SkRect b = k->getLocalClipBounds();
	float v[4] = {b.fLeft, b.fTop, b.fRight, b.fBottom};
	env->SetFloatArrayRegion(out, 0, 4, v);
	return k->isClipEmpty() ? JNI_FALSE : JNI_TRUE;
}

jboolean n_quick_reject(JNIEnv *, jclass, jlong p, jfloat l, jfloat t, jfloat r, jfloat b)
{
	Ctx *c = C(p);
	SkCanvas *k = c ? st(c) : nullptr;
	return k && k->quickReject(SkRect::MakeLTRB(l, t, r, b)) ? JNI_TRUE : JNI_FALSE;
}

#define DRAW_PROLOGUE Ctx *c = C(p); if (!c || !cv(c)) return

void n_draw_rect(JNIEnv *, jclass, jlong p, jfloat l, jfloat t, jfloat r, jfloat b)
{
	DRAW_PROLOGUE;
	SkRect rc = SkRect::MakeLTRB(l, t, r, b);
	c->canvas->drawRect(rc, c->paint);
	mark(c, rc);
}

void n_draw_round_rect(JNIEnv *, jclass, jlong p, jfloat l, jfloat t, jfloat r, jfloat b, jfloat rx, jfloat ry)
{
	DRAW_PROLOGUE;
	SkRect rc = SkRect::MakeLTRB(l, t, r, b);
	c->canvas->drawRoundRect(rc, rx, ry, c->paint);
	mark(c, rc);
}

void n_draw_oval(JNIEnv *, jclass, jlong p, jfloat l, jfloat t, jfloat r, jfloat b)
{
	DRAW_PROLOGUE;
	SkRect rc = SkRect::MakeLTRB(l, t, r, b);
	c->canvas->drawOval(rc, c->paint);
	mark(c, rc);
}

void n_draw_circle(JNIEnv *, jclass, jlong p, jfloat cx, jfloat cy, jfloat rad)
{
	DRAW_PROLOGUE;
	c->canvas->drawCircle(cx, cy, rad, c->paint);
	mark(c, SkRect::MakeLTRB(cx - rad, cy - rad, cx + rad, cy + rad));
}

void n_draw_arc(JNIEnv *, jclass, jlong p, jfloat l, jfloat t, jfloat r, jfloat b, jfloat start, jfloat sweep, jboolean center)
{
	DRAW_PROLOGUE;
	SkRect rc = SkRect::MakeLTRB(l, t, r, b);
	c->canvas->drawArc(rc, start, sweep, center, c->paint);
	mark(c, rc);
}

void n_draw_line(JNIEnv *, jclass, jlong p, jfloat x0, jfloat y0, jfloat x1, jfloat y1)
{
	DRAW_PROLOGUE;
	c->canvas->drawLine(x0, y0, x1, y1, c->paint);
	SkRect rc = SkRect::MakeLTRB(std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1));
	mark(c, rc, true);
}

/* mode: 0 = points, 1 = lines (pairs), 2 = polygon */
void n_draw_points(JNIEnv *env, jclass, jlong p, jint mode, jfloatArray arr, jint offset, jint count)
{
	DRAW_PROLOGUE;
	jsize len = env->GetArrayLength(arr);
	if (offset < 0 || count < 2 || offset + count > len)
		return;
	int n = count / 2;
	std::vector<SkPoint> pts(n);
	std::vector<float> tmp(count);
	env->GetFloatArrayRegion(arr, offset, count, tmp.data());
	SkRect bounds = SkRect::MakeLTRB(tmp[0], tmp[1], tmp[0], tmp[1]);
	for (int i = 0; i < n; i++) {
		pts[i] = {tmp[i * 2], tmp[i * 2 + 1]};
		bounds.fLeft = std::min(bounds.fLeft, pts[i].x());
		bounds.fTop = std::min(bounds.fTop, pts[i].y());
		bounds.fRight = std::max(bounds.fRight, pts[i].x());
		bounds.fBottom = std::max(bounds.fBottom, pts[i].y());
	}
	SkCanvas::PointMode pm = mode == 0 ? SkCanvas::kPoints_PointMode : mode == 1 ? SkCanvas::kLines_PointMode : SkCanvas::kPolygon_PointMode;
	c->canvas->drawPoints(pm, SkSpan<const SkPoint>(pts.data(), n), c->paint);
	mark(c, bounds, true);
}

void n_draw_path(JNIEnv *, jclass, jlong p, jlong gsk_path, jint fill_rule)
{
	DRAW_PROLOGUE;
	SkPath path;
	if (!skpath_from_gsk((void *)(intptr_t)gsk_path, fill_rule, &path))
		return;
	c->canvas->drawPath(path, c->paint);
	mark(c, path.getBounds());
}

void n_draw_paint(JNIEnv *, jclass, jlong p)
{
	DRAW_PROLOGUE;
	c->canvas->drawPaint(c->paint);
	mark_clip(c);
}

void n_draw_color(JNIEnv *, jclass, jlong p, jint color, jint blend)
{
	DRAW_PROLOGUE;
	if (blend_from(blend) != SkBlendMode::kSrcOver)
		g_blends++;
	c->canvas->drawColor((SkColor)color, blend_from(blend));
	mark_clip(c);
}

void n_trim(JNIEnv *, jclass, jint level)
{
	pthread_once(&g_skia_once, skia_init);
	skia_trim(level);
}

void n_draw_text(JNIEnv *env, jclass, jlong p, jstring text, jfloat x, jfloat y)
{
	DRAW_PROLOGUE;
	if (!text || !g_typeface)
		return;
	jsize n = env->GetStringLength(text);
	const jchar *u = env->GetStringChars(text, nullptr);
	std::vector<TextRun> runs;
	split_runs(u, n, runs);
	env->ReleaseStringChars(text, u);
	if (runs.empty())
		return;
	struct Item { sk_sp<SkTextBlob> blob; float w; };
	std::vector<Item> items;
	float total = 0;
	for (TextRun &r : runs) {
		SkFont f = make_font(c, r.face);
		float w = f.measureText(r.utf8.data(), r.utf8.size(), SkTextEncoding::kUTF8);
		sk_sp<SkTextBlob> blob = SkTextBlob::MakeFromText(r.utf8.data(), r.utf8.size(), f, SkTextEncoding::kUTF8);
		items.push_back({blob, w});
		total += w;
	}
	float ox = x - (c->text_align == 1 ? total / 2 : c->text_align == 2 ? total : 0);
	for (Item &it : items) {
		if (it.blob) {
			c->canvas->drawTextBlob(it.blob, ox, y, c->paint);
			SkRect b = it.blob->bounds();
			b.offset(ox, y);
			mark(c, b);
		}
		ox += it.w;
	}
}

/* a colour of the text's spans (r, g, b, a: 0..1) instead of the paint's, with its own alpha as on Android */
SkPaint span_paint(const Ctx *c, const float *rgba)
{
	SkPaint p = c->paint;
	if (rgba) {
		p.setShader(nullptr);
		p.setColor4f({rgba[0], rgba[1], rgba[2], rgba[3]});
	}
	return p;
}

} /* namespace */

/* text a view draws, from ATL's Layout and Canvas.drawText (android_text_Layout.c atl_draw_line): a run of glyphs of a
 * PangoFont as Pango placed them, with the canvas' current paint. The same Pango layout measured the text, so it is as
 * wide as the space measured for it, with kerning and joined scripts. */
EXPORT void atlskia_draw_glyphs(jlong p, void *font, const void *glyphs, int n, float x, float y, const float *rgba)
{
	DRAW_PROLOGUE;
	if (!font || !glyphs || n <= 0 || !gsk_ready())
		return;
	sk_sp<SkTextBlob> blob = glyph_blob(font, (const PGlyph *)glyphs, (unsigned)n);
	if (!blob)
		return;
	c->canvas->drawTextBlob(blob, x, y, span_paint(c, rgba));
	mark(c, blob->bounds().makeOffset(x, y));
}

/* a line under or through text */
EXPORT void atlskia_draw_text_line(jlong p, float x, float y, float w, float h, const float *rgba)
{
	DRAW_PROLOGUE;
	SkRect r = SkRect::MakeXYWH(x, y, w, h);
	SkPaint paint = span_paint(c, rgba);
	paint.setStyle(SkPaint::kFill_Style);
	c->canvas->drawRect(r, paint);
	mark(c, r);
}

namespace {

void n_draw_bitmap(JNIEnv *, jclass, jlong p, jlong tex, jint sl, jint st, jint sr, jint sb, jfloat dl, jfloat dt, jfloat dr, jfloat db)
{
	DRAW_PROLOGUE;
	sk_sp<SkImage> img = image_for_texture((void *)(intptr_t)tex);
	if (!img)
		return;
	SkRect dst = SkRect::MakeLTRB(dl, dt, dr, db);
	SkPaint ip = c->paint;
	ip.setShader(nullptr);
	ip.setStyle(SkPaint::kFill_Style);
	SkSamplingOptions sampling(SkFilterMode::kLinear);
	if (sr > sl && sb > st) {
		SkRect src = SkRect::MakeLTRB(sl, st, sr, sb);
		c->canvas->drawImageRect(img, src, dst, sampling, &ip, SkCanvas::kStrict_SrcRectConstraint);
	} else {
		c->canvas->drawImageRect(img, dst, sampling, &ip);
	}
	mark(c, dst);
}

#undef DRAW_PROLOGUE

JNINativeMethod METHODS[] = {
    {"nCreate", "()J", (void *)n_create},
    {"nDestroy", "(J)V", (void *)n_destroy},
    {"nRecCreate", "(II)J", (void *)n_rec_create},
    {"nMarkVideo", "(JFFJ)V", (void *)n_mark_video},
    {"nDrawGtkNode", "(JJ)V", (void *)n_draw_gtk_node},
    {"nRecFinish", "(J)J", (void *)n_rec_finish},
    {"nPicRef", "(J)V", (void *)n_pic_ref},
    {"nPicUnref", "(J)V", (void *)n_pic_unref},
    {"nDrawPicture", "(JJ)V", (void *)n_draw_picture},
    {"nPicTexture", "(JII)J", (void *)n_pic_texture},
    {"nNodeCreate", "()J", (void *)n_node_create},
    {"nNodeUnref", "(J)V", (void *)n_node_unref},
    {"nNodeProps", "(J[F[IJI)V", (void *)n_node_props},
    {"nNodeLayer", "(JZ[F[I)V", (void *)n_node_layer},
    {"nNodeEnd", "(JJ)V", (void *)n_node_end},
    {"nNodeDiscard", "(J)V", (void *)n_node_discard},
    {"nDrawNode", "(JJ)V", (void *)n_draw_node},
    {"nNodeTexture", "(JII)J", (void *)n_node_texture},
    {"nBegin", "(JII)Z", (void *)n_begin},
    {"nFlush", "(JJ)V", (void *)n_flush},
    {"nEnd", "(JJ)V", (void *)n_end},
    {"nActive", "(J)Z", (void *)n_active},
    {"nPending", "(J)Z", (void *)n_pending},
    {"nReadPixels", "(J[I)V", (void *)n_read_pixels},
    {"nPaint", "(J[F[IJ)V", (void *)n_paint},
    {"nSave", "(J)I", (void *)n_save},
    {"nSaveLayer", "(JZFFFFZI)I", (void *)n_save_layer},
    {"nRestore", "(J)V", (void *)n_restore},
    {"nSaveCount", "(J)I", (void *)n_save_count},
    {"nRestoreToCount", "(JI)V", (void *)n_restore_to_count},
    {"nTranslate", "(JFF)V", (void *)n_translate},
    {"nScale", "(JFF)V", (void *)n_scale},
    {"nRotate", "(JF)V", (void *)n_rotate},
    {"nConcat", "(J[F)V", (void *)n_concat},
    {"nSetMatrix", "(J[F)V", (void *)n_set_matrix},
    {"nGetMatrix", "(J[F)V", (void *)n_get_matrix},
    {"nClipRect", "(JFFFFZ)Z", (void *)n_clip_rect},
    {"nClipPath", "(JJIZ)Z", (void *)n_clip_path},
    {"nClipBounds", "(J[F)Z", (void *)n_clip_bounds},
    {"nQuickReject", "(JFFFF)Z", (void *)n_quick_reject},
    {"nDrawRect", "(JFFFF)V", (void *)n_draw_rect},
    {"nDrawRoundRect", "(JFFFFFF)V", (void *)n_draw_round_rect},
    {"nDrawOval", "(JFFFF)V", (void *)n_draw_oval},
    {"nDrawCircle", "(JFFF)V", (void *)n_draw_circle},
    {"nDrawArc", "(JFFFFFFZ)V", (void *)n_draw_arc},
    {"nDrawLine", "(JFFFF)V", (void *)n_draw_line},
    {"nDrawPoints", "(JI[FII)V", (void *)n_draw_points},
    {"nDrawPath", "(JJI)V", (void *)n_draw_path},
    {"nDrawPaint", "(J)V", (void *)n_draw_paint},
    {"nDrawColor", "(JII)V", (void *)n_draw_color},
    {"nDrawText", "(JLjava/lang/String;FF)V", (void *)n_draw_text},
    {"nTrim", "(I)V", (void *)n_trim},
    {"nDrawBitmap", "(JJIIIIFFFF)V", (void *)n_draw_bitmap},
};

} /* namespace */

EXPORT jint JNI_OnLoad(JavaVM *vm, void *)
{
	JNIEnv *env;
	if (vm->GetEnv((void **)&env, JNI_VERSION_1_6) != JNI_OK)
		return JNI_ERR;
	jclass k = env->FindClass("android/atl/SkiaCanvas");
	if (!k) {
		env->ExceptionClear();
		return JNI_ERR;
	}
	if (env->RegisterNatives(k, METHODS, sizeof(METHODS) / sizeof(METHODS[0])) != JNI_OK)
		return JNI_ERR;
	return JNI_VERSION_1_6;
}
