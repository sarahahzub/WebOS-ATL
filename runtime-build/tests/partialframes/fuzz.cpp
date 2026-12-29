/* fuzz.cpp: does drawing only what changed give the same pixels as drawing everything? Nested render nodes change at
 * random, frame after frame; each frame's changed areas (atlroot.inc rec_diff) are drawn into a kept picture, which must
 * then look like one drawn whole. Runs on any Linux machine: see build.sh. usage: fuzz [FRAMES] [SEEDS] [FIRST SEED] */
#include "../../build/32/atlskia/atlskia.cpp"
#include <random>

namespace {

const int W = 640, H = 400;
bool g_soft = getenv("FUZZ_SOFT") != nullptr;
std::mt19937 rnd;
int R(int n) { return (int)(rnd() % n); }
SkColor color() { return 0xff000000 | (rnd() & 0xffffff); }

struct Item {
	sk_sp<AtlNode> node = sk_make_sp<AtlNode>();
	std::vector<std::shared_ptr<Item>> kids;
	int depth, w, h, kind = R(9), at = R(16), extra = R(20);
	SkColor c = color();
	bool clip = false, layer = false, turned = false, picture = false;

	explicit Item(int d) : depth(d), w(160 >> d), h(120 >> d)
	{
		place();
		node->flags = R(2) ? NF_CLIP : 0;
		for (int i = 0; d < 3 && i < 2; i++)
			kids.push_back(std::make_shared<Item>(d + 1));
		record();
	}
	void place()
	{
		float *f = node->f;
		f[NP_LEFT] = R(depth ? w : 480), f[NP_TOP] = R(depth ? h : 280), f[NP_W] = w, f[NP_H] = h;
		f[NP_CL] = f[NP_CT] = 0, f[NP_CR] = w, f[NP_CB] = h, f[NP_PX] = w / 2.0f, f[NP_PY] = h / 2.0f;
	}
	void record()
	{
		SkPictureRecorder rec;
		SkCanvas *k = rec.beginRecording(SkRect::MakeWH(w, h));
		SkPaint p;
		p.setAntiAlias(g_soft);
		p.setColor(c);
		k->drawRect(SkRect::MakeWH(w, h / 8.0f), p);
		k->save();
		if (clip)
			k->clipRect(SkRect::MakeLTRB(5, 5, w - 5, h - 8), g_soft);
		k->translate(at, at / 2.0f);
		if (turned)
			k->rotate(20, w / 2.0f, h / 2.0f);
		switch (kind) {
		case 0: k->drawCircle(w / 2.0f, h / 2.0f, h / 3.0f, p); break;
		case 1: {
			SkFont font(g_fontmgr ? g_fontmgr->matchFamilyStyle(nullptr, SkFontStyle()) : nullptr, h / 4.0f);
			std::string s = "Text " + std::to_string(extra);
			k->drawSimpleText(s.data(), s.size(), SkTextEncoding::kUTF8, 5, h / 2.0f, font, p);
			break;
		}
		case 2: {
			SkPoint pts[] = {{0, 0}, {(float)w, (float)h}};
			SkColor4f cs[] = {SkColor4f::FromColor(c), SkColors::kBlack};
			p.setShader(SkShaders::LinearGradient(pts, SkGradient(SkGradient::Colors(cs, {}, SkTileMode::kClamp), {}), nullptr));
			k->drawRoundRect(SkRect::MakeLTRB(5, 5, w - 5, h - 5), 8, 8, p);
			break;
		}
		case 3: {
			SkPathBuilder b;
			b.moveTo(0, h / 2.0f);
			for (int i = 0; i < 8; i++)
				b.quadTo((i + 0.5f) * w / 8, h / 2.0f + (i % 2 ? -extra : extra), (i + 1) * w / 8.0f, h / 2.0f);
			p.setStyle(SkPaint::kStroke_Style);
			p.setStrokeWidth(3);
			k->drawPath(b.detach(), p);
			break;
		}
		case 4: k->drawLine(0, h / 2.0f, w, h / 2.0f, p); break;
		case 5: /* a fading edge: a mask over a layer */
			k->saveLayer(nullptr, nullptr);
			k->drawRect(SkRect::MakeWH(w, h / 2.0f), p);
			p.setBlendMode(SkBlendMode::kDstIn);
			p.setAlpha(extra * 12);
			k->drawRect(SkRect::MakeLTRB(w / 4.0f, 0, w / 2.0f, h), p);
			k->restore();
			break;
		case 6: { /* blurred, as a glow is */
			SkPaint q;
			q.setImageFilter(SkImageFilters::Blur(1 + extra / 4.0f, 1 + extra / 4.0f, nullptr));
			k->saveLayer(nullptr, &q);
			k->drawRect(SkRect::MakeXYWH(w / 4.0f, h / 4.0f, w / 3.0f, h / 3.0f), p);
			if (!kids.empty())
				k->drawDrawable(kids[0]->node.get());
			k->restore();
			break;
		}
		case 7: k->drawColor(SkColorSetA(c, 60)); break;
		default: k->drawOval(SkRect::MakeWH(w / 2.0f, h), p); break;
		}
		SkRect b = SkRect::MakeWH(w, h);
		if (layer)
			k->saveLayerAlpha(&b, 120);
		else
			k->save();
		for (auto &i : kids)
			k->drawDrawable(i->node.get());
		k->restore();
		k->restore();
		p = SkPaint();
		p.setColor(c);
		k->drawRect(SkRect::MakeLTRB(w - 5, h - 5, w, h), p);
		node->content = finish_recording(&rec);
	}
	void change()
	{
		float *f = node->f;
		switch (R(17)) {
		case 0: place(); break;
		case 1: f[NP_TX] = R(24) - 12 + R(4) / 4.0f; break;
		case 2: f[NP_ALPHA] = R(3) / 2.0f; break;
		case 3: f[NP_ROT] = R(3) * 15; break;
		case 4: f[NP_SX] = 0.5f + R(4) * 0.25f; break;
		case 5: node->flags ^= NF_CLIP; break;
		case 6:
			f[NP_OL] = f[NP_OT] = 4, f[NP_OR] = w - 4, f[NP_OB] = h - 4, f[NP_ORAD] = 8, f[NP_OALPHA] = 1;
			f[NP_Z] = R(3) * 6;
			node->flags = (node->flags & NF_CLIP) | NF_OUTLINE_RRECT | (R(2) ? NF_SHADOW : 0) | (R(2) ? NF_CLIP_OUTLINE : 0);
			break;
		case 7: std::shuffle(kids.begin(), kids.end(), rnd); record(); break;
		case 8:
			if (kids.size() > 1 && R(2))
				kids.erase(kids.begin());
			else if (depth < 3)
				kids.push_back(kids.empty() || R(3) ? std::make_shared<Item>(depth + 1) : kids[0]); /* or one twice */
			record();
			break;
		case 9: clip = !clip; record(); break;
		case 10: layer = !layer; record(); break;
		case 11: turned = !turned; record(); break;
		case 12: at = R(16); record(); break;
		case 13: c = color(); record(); break;
		case 14: kind = R(9); record(); break;
		case 15:
			node->layer.reset();
			if (R(2)) {
				node->layer.emplace();
				node->layer->setAlpha(R(256));
				if (R(2))
					node->layer->setBlendMode(SkBlendMode::kMultiply);
			}
			break;
		default: extra = R(20); record(); break;
		}
	}
};

/* one app run; frames that differ */
int run(unsigned seed, int frames, double *share)
{
	rnd.seed(seed);
	SkImageInfo info = SkImageInfo::MakeN32Premul(W, H);
	sk_sp<SkSurface> kept = SkSurfaces::Raster(info), plain = SkSurfaces::Raster(info), whole = SkSurfaces::Raster(info);
	std::vector<std::shared_ptr<Item>> top;
	for (int i = 0; i < 6; i++)
		top.push_back(std::make_shared<Item>(0));
	sk_sp<SkDrawable> last;
	int bad = 0, scale = 1 + seed % 2;
	unsigned long epoch = 0;
	for (int n = 1; n <= frames; n++) {
		for (int c = R(4); c > 0; c--) {
			Item *i = top[R(top.size())].get();
			while (!i->kids.empty() && R(3))
				i = i->kids[R(i->kids.size())].get();
			i->change();
		}
		if (!R(12))
			top[R(top.size())] = std::make_shared<Item>(0);
		if (!R(12))
			std::shuffle(top.begin(), top.end(), rnd);
		if (!last || R(3)) { /* else the view itself is not drawn again */
			SkPictureRecorder rec;
			SkCanvas *k = rec.beginRecording(SkRect::MakeWH(W, H));
			k->clear(0xff203040);
			for (auto &i : top)
				k->drawDrawable(i->node.get());
			last = finish_recording(&rec);
		}
		static sk_sp<SkDrawable> before;
		if (n == 1)
			before.reset();
		SkMatrix m = SkMatrix::Scale(scale, scale);
		SkRect all = SkRect::MakeWH(W, H);
		Damage d;
		d.window = SkIRect::MakeWH(W, H);
		d.walk = ++g_root_frame;
		d.epoch = epoch;
		d.light = W / 2.0f;
		bool part = before != nullptr;
		if (part)
			rec_diff(d, Recording::of(before.get()), Recording::of(last.get()), m, all);
		else {
			d.areas = {d.window};
			epoch = g_root_frame;
		}
		before = last;
		auto draw = [&](SkSurface *s, bool some, bool cull) {
			g_cull = some && cull ? epoch : 0;
			for (const SkIRect &a : d.areas) {
				SkCanvas *k = s->getCanvas();
				k->save();
				if (some)
					k->clipIRect(a);
				k->clear(SK_ColorTRANSPARENT);
				k->concat(m);
				k->drawDrawable(last.get());
				k->restore();
				if (!some)
					break;
			}
			g_cull = 0;
		};
		SkPixmap a, b, c;
		kept->peekPixels(&a), whole->peekPixels(&b), plain->peekPixels(&c);
		plain->writePixels(a, 0, 0);
		draw(kept.get(), part, true);
		draw(plain.get(), part, false); /* the same areas with nothing left out */
		if (d.areas.empty())
			d.areas = {d.window};
		else
			for (const SkIRect &a : d.areas)
				*share += (double)Damage::size(a) / (W * H);
		std::vector<SkIRect> areas = d.areas;
		d.areas = {d.window};
		draw(whole.get(), false, false);
		auto apart = [](uint32_t p, uint32_t q) {
			int worst = 0;
			for (int s = 0; s < 32; s += 8)
				worst = std::max(worst, std::abs((int)(p >> s & 255) - (int)(q >> s & 255)));
			return worst;
		};
		/* Skia rounds edges a little differently under another clip: a pixel is right if it is among its neighbours' */
		auto fits = [&](int x, int y) {
			uint32_t p = *a.addr32(x, y);
			for (int s = 0; s < 32; s += 8) {
				int v = p >> s & 255, lo = 255, hi = 0;
				for (int j = std::max(0, y - 1); j <= std::min(H - 1, y + 1); j++)
					for (int i = std::max(0, x - 1); i <= std::min(W - 1, x + 1); i++)
						lo = std::min(lo, (int)(*b.addr32(i, j) >> s & 255)), hi = std::max(hi, (int)(*b.addr32(i, j) >> s & 255));
				if (v < lo - 6 || v > hi + 6)
					return false;
			}
			return true;
		};
		int diff = 0, most = 0, outside = 0; /* left out though it was needed; not drawn again though it changed */
		SkIRect at = SkIRect::MakeEmpty();
		for (int y = 0; y < H; y++)
			for (int x = 0; x < W; x++) {
				bool in = std::any_of(areas.begin(), areas.end(), [&](const SkIRect &r) { return r.contains(x, y); });
				uint32_t p = *a.addr32(x, y), q = in ? *c.addr32(x, y) : *b.addr32(x, y);
				if (p == q || apart(p, q) <= 3 || (!in && fits(x, y)))
					continue;
				diff++, most = std::max(most, apart(p, q)), at.join(SkIRect::MakeXYWH(x, y, 1, 1));
				outside += !in;
			}
		if (diff > 8 || diff > outside) { /* a few pixels: thin lines, whose rounding adds up */
			if (!bad++)
				printf("seed %u frame %d: %d pixels differ (at most %d, %d outside of the %zu areas) in %d,%d %dx%d\n", seed, n, diff,
				       most, outside, areas.size(), at.fLeft, at.fTop, at.width(), at.height());
			before.reset(); /* starts anew: each fault counts once */
		}
	}
	return bad;
}

} /* namespace */

int main(int argc, char **argv)
{
	int frames = argc > 1 ? atoi(argv[1]) : 300, seeds = argc > 2 ? atoi(argv[2]) : 40, first = argc > 3 ? atoi(argv[3]) : 1, bad = 0;
	double share = 0;
	pthread_once(&g_skia_once, skia_init);
	for (int s = first; s < first + seeds; s++)
		bad += run(s, frames, &share);
	printf("%d of %d frames differ; %.1f %% of the window drawn a frame\n", bad, frames * seeds, 100 * share / (frames * seeds));
	puts(bad ? "FAIL" : "PASS");
	return bad != 0;
}
