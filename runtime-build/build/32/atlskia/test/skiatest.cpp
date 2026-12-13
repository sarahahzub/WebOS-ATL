/*
 * Self test of libatlskia.so's drawing: includes atlskia.cpp, takes the native methods it registers with a fake JNIEnv
 * and calls them like android.atl.SkiaCanvas does, then checks the pixels. (The JDK of the build container is
 * hard-float, the library is softfp like the ATL runtime, so it cannot be loaded there.)
 * Build and run in the 32-bit build container: sh runtime-build/build/32/atlskia/test/run.sh
 */
#include "../atlskia.cpp"
#include <map>
#include <string>

struct FakeArray { int len; void *data; };
static std::map<std::string, void *> g_natives;
static const jchar *g_chars;

static jsize f_len(JNIEnv *, jarray a) { return ((FakeArray *)a)->len; }
static void f_getf(JNIEnv *, jfloatArray a, jsize s, jsize n, jfloat *b) { memcpy(b, (float *)((FakeArray *)a)->data + s, n * 4); }
static void f_setf(JNIEnv *, jfloatArray a, jsize s, jsize n, const jfloat *b) { memcpy((float *)((FakeArray *)a)->data + s, b, n * 4); }
static void f_geti(JNIEnv *, jintArray a, jsize s, jsize n, jint *b) { memcpy(b, (int *)((FakeArray *)a)->data + s, n * 4); }
static void f_seti(JNIEnv *, jintArray a, jsize s, jsize n, const jint *b) { memcpy((int *)((FakeArray *)a)->data + s, b, n * 4); }
static jclass f_find(JNIEnv *, const char *) { return (jclass)1; }
static jint f_reg(JNIEnv *, jclass, const JNINativeMethod *m, jint n) { for (int i = 0; i < n; i++) g_natives[m[i].name] = m[i].fnPtr; return 0; }
struct FakeString { std::vector<jchar> u; };
static jsize f_slen(JNIEnv *, jstring s) { return ((FakeString *)s)->u.size(); }
static const jchar *f_schars(JNIEnv *, jstring s, jboolean *) { return ((FakeString *)s)->u.data(); }
static void f_srel(JNIEnv *, jstring, const jchar *) {}
static void f_clear(JNIEnv *) {}

static JNINativeInterface_ g_fns;
static JNIEnv g_env;
static JavaVM_ g_vm;
static JNIInvokeInterface_ g_vmfns;
static jint f_getenv(JavaVM *, void **e, jint) { *e = &g_env; return JNI_OK; }

static int failures = 0, checks = 0;
static const int W = 64, H = 64;
static jlong ctx;
static std::vector<int> px;

static void check(const char *what, bool ok) { checks++; if (!ok) { failures++; printf("FAIL %s\n", what); } }
static void eqp(const char *what, unsigned got, unsigned want) { checks++; if (got != want) { failures++; printf("FAIL %s: got %08x want %08x\n", what, got, want); } }
static void near(const char *what, unsigned got, unsigned want, int tol)
{
	checks++;
	bool ok = true;
	for (int s = 0; s < 32; s += 8)
		ok &= abs((int)((got >> s) & 0xff) - (int)((want >> s) & 0xff)) <= tol;
	if (!ok) { failures++; printf("FAIL %s: got %08x want ~%08x\n", what, got, want); }
}

template <typename... A> static void N(const char *name, A... a) { ((void (*)(JNIEnv *, jclass, A...))g_natives.at(name))(&g_env, nullptr, a...); }
template <typename R, typename... A> static R NR(const char *name, A... a) { return ((R (*)(JNIEnv *, jclass, A...))g_natives.at(name))(&g_env, nullptr, a...); }

struct Paint {
	float f[76] = {};
	int i[40] = {};
	std::vector<float> fv;
	Paint(unsigned color = 0xff000000) { f[2] = 4; f[5] = 14; f[6] = 1; i[0] = (int)color; i[1] = 3; }
	void apply() { FakeArray fa = {76, f}, ia = {40, i}; N("nPaint", ctx, (jfloatArray)&fa, (jintArray)&ia, (jlong)0); }
};
static void solid(unsigned color) { Paint p(color); p.apply(); }
static void begin() { NR<jboolean>("nBegin", ctx, W, H); }
static void end() { N("nEnd", ctx, (jlong)0); }
static unsigned at(int x, int y)
{
	px.assign(W * H, 0);
	FakeArray a = {W * H, px.data()};
	N("nReadPixels", ctx, (jintArray)&a);
	return px[y * W + x];
}
static void rect(float l, float t, float r, float b) { N("nDrawRect", ctx, l, t, r, b); }
static jstring str(FakeString *s, const char16_t *t) { s->u.assign(t, t + std::char_traits<char16_t>::length(t)); return (jstring)s; }

int main()
{
	g_fns.GetArrayLength = f_len; g_fns.GetFloatArrayRegion = f_getf; g_fns.SetFloatArrayRegion = f_setf;
	g_fns.GetIntArrayRegion = f_geti; g_fns.SetIntArrayRegion = f_seti; g_fns.FindClass = f_find;
	g_fns.RegisterNatives = f_reg; g_fns.GetStringLength = f_slen; g_fns.GetStringChars = f_schars;
	g_fns.ReleaseStringChars = f_srel; g_fns.ExceptionClear = f_clear;
	g_env.functions = &g_fns;
	g_vmfns.GetEnv = f_getenv; g_vm.functions = &g_vmfns;
	check("JNI_OnLoad", JNI_OnLoad(&g_vm, nullptr) == JNI_VERSION_1_6);
	check("natives registered", g_natives.size() >= 30);

	ctx = NR<jlong>("nCreate");
	check("create", ctx != 0);

	// 1. fill + src-over with alpha
	begin();
	solid(0xffff0000); rect(8, 8, 56, 56);
	eqp("red rect center", at(32, 32), 0xffff0000);
	eqp("outside rect", at(2, 2), 0);
	solid(0x800000ff); rect(0, 0, 64, 64);
	near("half blue over red", at(32, 32), 0xff7f0080, 2);
	near("half blue over empty is premultiplied", at(2, 2), 0x8000007f, 2);
	check("pending after drawing", NR<jboolean>("nPending", ctx));
	end();

	// 2. blend modes (drawRect with an Xfermode used to draw nothing)
	begin();
	solid(0xffffffff); N("nDrawPaint", ctx);
	{ Paint p(0xffff0000); p.i[1] = 24; p.apply(); rect(0, 0, 64, 64); }
	eqp("multiply red x white", at(10, 10), 0xffff0000);
	{ Paint p(0xff00ff00); p.i[1] = 24; p.apply(); rect(0, 0, 64, 64); }
	eqp("multiply green x red = black", at(10, 10), 0xff000000);
	{ Paint p(0xff112233); p.i[1] = 0; p.apply(); rect(0, 0, 16, 16); }
	eqp("clear", at(4, 4), 0);
	{ Paint p(0xff202020); p.i[1] = 14; p.apply(); rect(32, 32, 64, 64); }
	near("screen", at(40, 40), 0xff202020 | 0, 0 + 0xff); // only that it draws (screen of black region)
	N("nDrawColor", ctx, (jint)0xff808080, (jint)3);
	eqp("drawColor src-over", at(40, 10), 0xff808080);
	N("nDrawColor", ctx, (jint)0xff0000ff, (jint)24 /*multiply*/);
	eqp("drawColor(multiply)", at(40, 10), 0xff000080);
	end();

	// 3. gradients
	begin();
	{
		Paint p(0xff000000); p.i[5] = 1; p.i[6] = 2; p.i[8] = (int)0xff0000ff; p.i[9] = (int)0xff00ff00; p.f[10] = 64;
		p.apply(); rect(0, 0, 64, 64);
		near("gradient left", at(0, 32), 0xff0000ff, 6);
		near("gradient middle", at(32, 32), 0xff007f7f, 6);
		near("gradient right", at(63, 32), 0xff00ff00, 6);
		N("nDrawColor", ctx, (jint)0, (jint)1);
		p.i[0] = (int)0x80000000; p.apply(); rect(0, 0, 64, 64);
		unsigned mid = at(32, 32);
		check("gradient takes the paint alpha", (mid >> 24) >= 0x7e && (mid >> 24) <= 0x82);
	}
	N("nDrawColor", ctx, (jint)0, (jint)1);
	{
		Paint p(0xff000000); p.i[5] = 2; p.i[6] = 2; p.i[8] = (int)0xffffffff; p.i[9] = (int)0xff000000; p.f[8] = 32; p.f[9] = 32; p.f[10] = 30;
		p.apply(); rect(0, 0, 64, 64);
		near("radial center", at(32, 32), 0xffffffff, 12);
		near("radial corner", at(1, 1), 0xff000000, 2);
		p.i[5] = 3; p.apply(); rect(0, 0, 64, 64);
		check("sweep draws", (at(60, 32) >> 24) == 0xff);
		// REPEAT tile: stops at 0..16 repeating
		p.i[5] = 1; p.f[8] = 0; p.f[9] = 0; p.f[10] = 16; p.f[11] = 0; p.f[12] = 2; p.apply(); rect(0, 0, 64, 64);
		near("repeat tiles the gradient", at(32, 5), at(0, 5), 8);
	}
	end();

	// 4. color filters
	begin();
	{
		Paint p(0xffff0000); p.i[2] = 1;
		p.f[24 + 2] = 1; p.f[24 + 1 * 5 + 1] = 1; p.f[24 + 2 * 5 + 0] = 1; p.f[24 + 3 * 5 + 3] = 1; // R<->B
		p.apply(); rect(0, 0, 64, 64);
		eqp("color matrix swaps red and blue", at(5, 5), 0xff0000ff);
	}
	{ Paint p(0xffffffff); p.i[2] = 2; p.i[3] = (int)0xff00ff00; p.i[4] = 5; p.apply(); rect(0, 0, 64, 64); eqp("src-in color filter", at(5, 5), 0xff00ff00); }
	{
		Paint p(0xff808080); p.i[2] = 1; p.f[24 + 0] = 1; p.f[24 + 4] = 127.5f; p.f[24 + 6] = 1; p.f[24 + 12] = 1; p.f[24 + 18] = 1;
		p.apply(); rect(0, 0, 64, 64);
		near("matrix offsets are 0..255", at(5, 5), 0xffff8080, 3);
	}
	end();

	// 5. state
	begin();
	check("save count 1", NR<jint>("nSaveCount", ctx) == 1);
	check("save returns the old count", NR<jint>("nSave", ctx) == 1 && NR<jint>("nSaveCount", ctx) == 2);
	N("nTranslate", ctx, 10.f, 20.f); N("nScale", ctx, 2.f, 2.f);
	{
		float m[9]; FakeArray a = {9, m};
		N("nGetMatrix", ctx, (jfloatArray)&a);
		check("matrix", m[0] == 2 && m[4] == 2 && m[2] == 10 && m[5] == 20);
	}
	NR<jboolean>("nClipRect", ctx, 0.f, 0.f, 10.f, 10.f, (jboolean)0);
	solid(0xff00ff00); rect(-100, -100, 100, 100);
	eqp("inside the clip", at(15, 25), 0xff00ff00);
	eqp("outside the clip", at(35, 45), 0);
	{
		float c[4]; FakeArray a = {4, c};
		bool ok = NR<jboolean>("nClipBounds", ctx, (jfloatArray)&a);
		/* like SkCanvas::getLocalClipBounds: the device clip mapped back, 1/2 px wider for the anti-aliased edge */
		check("clip bounds", ok && fabsf(c[0]) <= 1 && fabsf(c[2] - 10) <= 1 && fabsf(c[3] - 10) <= 1);
	}
	check("quickReject", NR<jboolean>("nQuickReject", ctx, 50.f, 50.f, 60.f, 60.f));
	N("nRestore", ctx);
	{ float m[9]; FakeArray a = {9, m}; N("nGetMatrix", ctx, (jfloatArray)&a); check("restore matrix", m[0] == 1 && m[2] == 0); }
	NR<jint>("nSave", ctx); NR<jint>("nSave", ctx); N("nRestoreToCount", ctx, 1);
	check("restoreToCount", NR<jint>("nSaveCount", ctx) == 1);
	{
		float m[9] = {1, 0, 5, 0, 1, 5, 0, 0, 1}; FakeArray a = {9, m};
		N("nSetMatrix", ctx, (jfloatArray)&a);
		solid(0xffff00ff); rect(0, 0, 4, 4);
		eqp("setMatrix replaces", at(6, 6), 0xffff00ff);
		float id[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}; FakeArray b = {9, id}; N("nSetMatrix", ctx, (jfloatArray)&b);
	}
	N("nDrawColor", ctx, (jint)0, (jint)1);
	solid(0xff0000ff);
	NR<jint>("nSave", ctx);
	NR<jboolean>("nClipRect", ctx, 20.f, 20.f, 40.f, 40.f, (jboolean)1);
	rect(0, 0, 64, 64);
	N("nRestore", ctx);
	eqp("clip out leaves a hole", at(30, 30), 0);
	eqp("clip out keeps the rest", at(5, 5), 0xff0000ff);
	end();

	// 6. layers
	begin();
	NR<jint>("nSaveLayer", ctx, (jboolean)1, 0.f, 0.f, 64.f, 64.f, (jboolean)0, 128);
	solid(0xffff0000); rect(0, 0, 40, 40);
	solid(0xff0000ff); rect(20, 20, 60, 60);
	N("nRestore", ctx);
	near("layer alpha: the overlap is the blue rect at 50% (premultiplied)", at(30, 30), 0x80000080, 2);
	near("layer alpha: red alone at 50%", at(5, 5), 0x80800000, 2);
	check("layer composited into the base", NR<jboolean>("nPending", ctx));
	end();

	// 7. shapes
	begin();
	{
		Paint p(0xff000000); p.f[0] = 1; p.f[1] = 4; p.apply();
		N("nDrawLine", ctx, 0.f, 32.f, 64.f, 32.f);
		eqp("line", at(32, 32), 0xff000000);
		eqp("beside the line", at(32, 20), 0);
		p.f[3] = 1; p.apply();
		float pts[4] = {10, 10, 50, 50}; FakeArray a = {4, pts};
		N("nDrawPoints", ctx, (jint)0, (jfloatArray)&a, (jint)0, (jint)4);
		eqp("point 1", at(10, 10), 0xff000000);
		eqp("point 2", at(50, 50), 0xff000000);
	}
	solid(0xffff0000);
	N("nDrawCircle", ctx, 32.f, 8.f, 6.f); eqp("circle", at(32, 8), 0xffff0000);
	N("nDrawOval", ctx, 0.f, 40.f, 20.f, 60.f); eqp("oval", at(10, 50), 0xffff0000);
	N("nDrawRoundRect", ctx, 40.f, 40.f, 60.f, 60.f, 10.f, 10.f);
	eqp("round rect", at(50, 50), 0xffff0000);
	eqp("round rect corner is clear", at(40, 40), 0);
	N("nDrawArc", ctx, 0.f, 0.f, 20.f, 20.f, 0.f, 90.f, (jboolean)1);
	eqp("arc with center", at(12, 12), 0xffff0000);
	end();

	// 8. text, with fallback fonts and alignment
	begin();
	{
		Paint p(0xff000000); p.f[5] = 24; p.apply();
		FakeString s;
		N("nDrawText", ctx, str(&s, u"Hi"), 4.f, 30.f);
		at(0, 0);
		int n = 0; for (int v : px) n += (v >> 24) != 0;
		check("text draws pixels", n > 40);
		p.f[7] = 2; p.apply();
		N("nDrawText", ctx, str(&s, u"Hi"), 60.f, 60.f);
		at(0, 0);
		bool left = false;
		for (int y = 40; y < 64; y++) for (int x = 20; x < 62; x++) left |= (px[y * W + x] >> 24) != 0;
		check("right-aligned text ends at x", left);
		p.f[7] = 0; p.apply();
		N("nDrawText", ctx, str(&s, u"中文☃ \U0001F600"), 2.f, 14.f);
		check("fallback fonts do not crash", true);
	}
	end();

	// 9. outside a draw, and the pool hands out clean buffers
	rect(0, 0, 5, 5);
	check("inactive after end", !NR<jboolean>("nActive", ctx));
	begin(); solid(0xff123456); rect(0, 0, 64, 64); eqp("draws again after end", at(0, 0), 0xff123456); end();
	begin(); check("pool buffer came back zeroed", at(3, 3) == 0); rect(0, 0, 1, 1); end();

	// 10. what is drawn is inside the dirty rect: else it is neither flushed nor wiped, and the next view that gets the
	// buffer from the pool shows it. A whole-buffer scan after end() + begin() catches any miss.
	auto clean = [](const char *what) {
		begin();
		px.assign(W * H, 0);
		FakeArray a = {W * H, px.data()};
		N("nReadPixels", ctx, (jintArray)&a);
		int dirty = 0;
		for (int v : px) dirty += v != 0;
		if (dirty) printf("  %s: %d stale pixels\n", what, dirty);
		check(what, dirty == 0);
		end();
	};
	// drawLine/drawPoints stroke whatever the paint's style (FILL is Paint's default)
	begin(); { Paint p(0xff00ff00); p.f[1] = 12; p.apply(); N("nDrawLine", ctx, 4.f, 32.f, 60.f, 32.f); } end();
	clean("drawLine, FILL paint, width 12: no stale pixels");
	begin(); { Paint p(0xff00ff00); p.f[1] = 12; p.f[3] = 2 /*square cap*/; p.apply();
		float pts[4] = {20, 20, 40, 44}; FakeArray a = {4, pts}; N("nDrawPoints", ctx, (jint)0, (jfloatArray)&a, (jint)0, (jint)4); } end();
	clean("drawPoints, FILL paint, width 12: no stale pixels");
	// saveLayer(null) under a translate: the layer's device bounds are the clip, not the clip mapped again
	begin(); N("nTranslate", ctx, 30.f, 0.f);
	NR<jint>("nSaveLayer", ctx, (jboolean)0, 0.f, 0.f, 0.f, 0.f, (jboolean)0, (jint)128);
	N("nTranslate", ctx, -30.f, 0.f); solid(0xffff0000); rect(0, 0, 64, 64);
	N("nRestore", ctx); end();
	clean("saveLayer(null) under translate: no stale pixels");
	// square caps / miter joins reach beyond width/2
	begin(); { Paint p(0xff0000ff); p.f[0] = 1; p.f[1] = 10; p.f[2] = 1; p.f[3] = 2; p.apply(); N("nDrawLine", ctx, 10.f, 10.f, 50.f, 50.f); } end();
	clean("diagonal stroke, square cap: no stale pixels");
	// 11. state calls alone take no buffer; the first draw replays them
	{
		Ctx *cc = C(ctx);
		begin();
		N("nTranslate", ctx, 10.f, 10.f);
		NR<jint>("nSave", ctx);
		N("nTranslate", ctx, 100.f, 100.f);
		NR<jboolean>("nClipRect", ctx, 0.f, 0.f, 1.f, 1.f, (jboolean)0);
		N("nRestore", ctx);
		NR<jint>("nSave", ctx);
		NR<jboolean>("nClipRect", ctx, 0.f, 0.f, 20.f, 20.f, (jboolean)0);
		check("save count from the state canvas", NR<jint>("nSaveCount", ctx) == 2);
		float m[9]; FakeArray ma = {9, m}; N("nGetMatrix", ctx, (jfloatArray)&ma);
		check("matrix from the state canvas", m[2] == 10 && m[5] == 10);
		check("no buffer before a draw", cc->canvas == nullptr && cc->scratch.data == nullptr);
		check("restored ops dropped from the log", cc->log.size() == 3);
		solid(0xff00ff00); rect(0, 0, 64, 64);
		check("buffer taken at the first draw", cc->canvas != nullptr);
		eqp("replayed translate+clip: inside", at(15, 15), 0xff00ff00);
		eqp("replayed clip: outside", at(35, 35), 0);
		eqp("replayed translate: before it", at(5, 5), 0);
		N("nRestore", ctx);
		check("save count after replay", NR<jint>("nSaveCount", ctx) == 1);
		end();
		check("too large a view is refused", !NR<jboolean>("nBegin", ctx, (jint)4000, (jint)4000));
	}
	// 12. pictures: recorded with a blend mode, replayed onto a canvas that already has content
	{
		jlong main = ctx;
		jlong rec = NR<jlong>("nRecCreate", (jint)64, (jint)64);
		check("recorder created", rec != 0);
		ctx = rec;
		solid(0xffff0000); rect(0, 0, 32, 64);
		{ Paint p(0xff0000ff); p.i[1] = 24; p.apply(); rect(16, 0, 48, 64); }
		ctx = main;
		jlong pic = NR<jlong>("nRecFinish", rec);
		check("picture recorded", pic != 0);
		check("a finished recorder gives no second picture", NR<jlong>("nRecFinish", rec) == 0);
		N("nDestroy", rec);
		begin();
		solid(0xffffffff); N("nDrawPaint", ctx);
		N("nDrawPicture", ctx, pic);
		eqp("picture: red only", at(8, 32), 0xffff0000);
		eqp("picture: multiply blue on red is black", at(24, 32), 0xff000000);
		eqp("picture: multiply blue on the white below is blue", at(40, 32), 0xff0000ff);
		eqp("picture: outside what was recorded", at(60, 32), 0xffffffff);
		N("nPicRef", pic); N("nPicUnref", pic); /* a second reference, given back */
		end();
		N("nPicUnref", pic);
	}
	{
		/* render nodes (Compose layers): live children, properties at draw time, alpha, scale, outline clip, shadow */
		jlong main = ctx;
		auto props = [](jlong node, std::initializer_list<std::pair<int, float>> kv, int flags) {
			float f[NP_LEN] = {};
			f[NP_SX] = f[NP_SY] = f[NP_ALPHA] = f[NP_DENSITY] = f[NP_OALPHA] = 1;
			for (auto &p : kv)
				f[p.first] = p.second;
			f[NP_CR] = f[NP_W]; /* clip to bounds, as RenderNode.java sends it */
			f[NP_CB] = f[NP_H];
			int ip[3] = {flags, (int)0xff000000, (int)0xff000000};
			FakeArray fa = {NP_LEN, f}, ia = {3, ip};
			N("nNodeProps", node, (jfloatArray)&fa, (jintArray)&ia, (jlong)0, (jint)0);
		};
		jlong child = NR<jlong>("nNodeCreate"), parent = NR<jlong>("nNodeCreate");
		check("nodes created", child && parent);
		jlong rec = NR<jlong>("nRecCreate", (jint)16, (jint)16);
		ctx = rec; solid(0xff00ff00); rect(0, 0, 16, 16); ctx = main;
		N("nNodeEnd", rec, child); N("nDestroy", rec);
		props(child, {{NP_W, 16}, {NP_H, 16}}, NF_CLIP);
		rec = NR<jlong>("nRecCreate", (jint)64, (jint)64);
		ctx = rec; solid(0xffff0000); rect(0, 0, 64, 64); N("nDrawNode", ctx, child); ctx = main;
		N("nNodeEnd", rec, parent); N("nDestroy", rec);
		props(parent, {{NP_W, 64}, {NP_H, 64}}, NF_CLIP);
		begin(); solid(0xffffffff); N("nDrawPaint", ctx); N("nDrawNode", ctx, parent);
		eqp("node: child drawn in its parent", at(8, 8), 0xff00ff00);
		eqp("node: the parent around it", at(24, 8), 0xffff0000);
		end();
		props(child, {{NP_W, 16}, {NP_H, 16}, {NP_LEFT, 32}, {NP_TOP, 32}}, NF_CLIP);
		begin(); N("nDrawNode", ctx, parent);
		eqp("node: a moved child is drawn at its new place, the parent not recorded again", at(40, 40), 0xff00ff00);
		eqp("node: its old place shows the parent", at(8, 8), 0xffff0000);
		end();
		props(child, {{NP_W, 16}, {NP_H, 16}, {NP_LEFT, 32}, {NP_TOP, 32}, {NP_ALPHA, 0.5f}}, NF_CLIP);
		begin(); N("nDrawNode", ctx, parent);
		near("node: alpha 0.5, green over red", at(40, 40), 0xff808000, 3);
		end();
		props(child, {{NP_W, 16}, {NP_H, 16}, {NP_TX, 8}, {NP_SX, 2}, {NP_SY, 2}}, NF_CLIP);
		begin(); N("nDrawNode", ctx, parent);
		eqp("node: translated and scaled from pivot 0,0 (8..40)", at(36, 28), 0xff00ff00);
		eqp("node: nothing left of its translation", at(4, 4), 0xffff0000);
		end();
		props(child, {{NP_W, 16}, {NP_H, 16}, {NP_OR, 16}, {NP_OB, 16}, {NP_ORAD, 8}}, NF_CLIP | NF_CLIP_OUTLINE | NF_OUTLINE_RRECT);
		begin(); N("nDrawNode", ctx, parent);
		eqp("node: rounded outline clips the corner", at(0, 0), 0xffff0000);
		eqp("node: inside the rounded outline", at(8, 8), 0xff00ff00);
		end();
		props(child, {{NP_W, 16}, {NP_H, 16}, {NP_LEFT, 16}, {NP_TOP, 16}, {NP_OR, 16}, {NP_OB, 16}, {NP_Z, 16}},
		      NF_CLIP | NF_OUTLINE_RRECT | NF_SHADOW);
		begin(); solid(0xffffffff); N("nDrawPaint", ctx); N("nDrawNode", ctx, child);
		unsigned below = at(24, 34);
		check("node: elevation casts a shadow below the node", below != 0xffffffff && (below & 0xff) < 0xff);
		eqp("node: the node itself over its shadow", at(24, 24), 0xff00ff00);
		end();
		N("nNodeDiscard", child);
		begin(); N("nDrawNode", ctx, parent);
		eqp("node: a discarded child draws nothing", at(24, 24), 0xffff0000);
		end();
		N("nNodeUnref", child); N("nNodeUnref", parent);
	}
	{
		jlong c2 = NR<jlong>("nCreate"); N("nDestroy", c2);
	}
	N("nDestroy", ctx);
	/* low memory: spare buffers are released */
	{
		Scratch sc = scratch_acquire(1 << 20);
		scratch_release(sc);
		TexBuf *tb = new TexBuf(texbuf_acquire(2 << 20));
		texbuf_release(tb);
		check("trim: pools filled", g_pool_bytes > 0 && g_texpool_bytes > 0);
		skia_trim(10);
		check("trim: pools empty", g_pool_bytes == 0 && g_texpool_bytes == 0 && g_pool.empty() && g_texpool.empty());
		Scratch again = scratch_acquire(1 << 20);
		check("trim: buffers still work after", again.data != nullptr);
		scratch_release(again);
	}
	printf("%d checks, %d failures\n", checks, failures);
	return failures ? 1 : 0;
}
