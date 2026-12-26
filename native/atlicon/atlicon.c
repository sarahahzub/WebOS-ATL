/* libatlicon.so: the pixel loops of ../../manager/build/manager/atlicon.py, which loads it with ctypes. The results are the
 * same as those of the Python loops, byte for byte (../../manager/build/tests/test_icon_art.py), so a TV that cannot load
 * it only takes longer. Every function checks the lengths it gets and returns 0 if they do not fit the sizes. Build with
 * -ffp-contract=off: a fused multiply-add rounds differently. */
#include <stddef.h>
#include <stdint.h>

#define API __attribute__((visibility("default")))

static inline int least(int a, int b) { return a < b ? a : b; }
static inline double lower(double a, double b) { return a < b ? a : b; }
static inline double higher(double a, double b) { return a > b ? a : b; }

/* w x h RGBA pixels take len bytes (at most 4096 x 4096 pixels, the limit of atlicon.decode) */
static int fits(int w, int h, size_t len)
{
	return w > 0 && h > 0 && (uint64_t)w * h <= 4096 * 4096 && (uint64_t)w * h * 4 == len;
}

/* undoes the PNG filters of h rows of stride bytes, each behind its filter byte, in place; bpp: bytes to the pixel on the
 * left. Nothing is changed if a row is missing or has an unknown filter. */
API int atlicon_unfilter(uint8_t *raw, size_t len, int from, int h, int stride, int bpp)
{
	if (from < 0 || h <= 0 || stride <= 0 || bpp <= 0 || from + ((uint64_t)stride + 1) * h > len)
		return 0;
	raw += from;
	for (int y = 0; y < h; y++)
		if (raw[((size_t)stride + 1) * y] > 4)
			return 0;
	const uint8_t *up = NULL;
	for (int y = 0; y < h; y++, up = raw, raw += stride) {
		int filter = *raw++;
		for (int i = 0; filter && i < stride; i++) {
			int a = i < bpp ? 0 : raw[i - bpp], b = up ? up[i] : 0, c = up && i >= bpp ? up[i - bpp] : 0;
			if (filter == 1) {
				raw[i] += a;
			} else if (filter == 2) {
				raw[i] += b;
			} else if (filter == 3) {
				raw[i] += (a + b) >> 1;
			} else {
				int pa = b > c ? b - c : c - b, pb = a > c ? a - c : c - a, pc = a + b - 2 * c;
				if (pc < 0)
					pc = -pc;
				raw[i] += pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
			}
		}
	}
	return 1;
}

/* the colours count as much as the pixel is opaque */
static inline void add(double *sum, const uint8_t *p, double weight)
{
	for (int c = 0; c < 3; c++)
		sum[c] += p[c] * p[3] / 255 * weight;
	sum[3] += p[3] * weight;
}

/* area average (down) or bilinear (up); dst is all zero when it comes */
API int atlicon_resize(const uint8_t *src, size_t src_len, int w, int h, uint8_t *dst, size_t dst_len, int dw, int dh)
{
	if (!fits(w, h, src_len) || !fits(dw, dh, dst_len))
		return 0;
	const double sx = (double)w / dw, sy = (double)h / dh;
	for (int y = 0; y < dh; y++) {
		for (int x = 0; x < dw; x++, dst += 4) {
			double sum[4] = {0}, total = 0;
			if (sx <= 1 && sy <= 1) {
				double cx = (x + 0.5) * sx - 0.5, cy = (y + 0.5) * sy - 0.5;
				int x0 = (int)cx, y0 = (int)cy, x1 = least(w - 1, x0 + 1), y1 = least(h - 1, y0 + 1);
				double tx = higher(0, cx - x0), ty = higher(0, cy - y0);
				add(sum, src + ((size_t)y0 * w + x0) * 4, (1 - tx) * (1 - ty));
				add(sum, src + ((size_t)y0 * w + x1) * 4, tx * (1 - ty));
				add(sum, src + ((size_t)y1 * w + x0) * 4, (1 - tx) * ty);
				add(sum, src + ((size_t)y1 * w + x1) * 4, tx * ty);
				total = 1;
			} else {
				double left = x * sx, right = (x + 1) * sx, top = y * sy, bottom = (y + 1) * sy;
				int x1 = least(w, (int)(right + 0.999999)), y1 = least(h, (int)(bottom + 0.999999));
				for (int j = (int)top; j < y1; j++) {
					double wy = lower(bottom, j + 1) - higher(top, j);
					if (wy <= 0)
						continue;
					for (int i = (int)left; i < x1; i++) {
						double wx = lower(right, i + 1) - higher(left, i);
						if (wx <= 0)
							continue;
						add(sum, src + ((size_t)j * w + i) * 4, wx * wy);
						total += wx * wy;
					}
				}
			}
			if (total == 0)
				continue;
			double alpha = sum[3] / total;
			if (alpha > 0.5) {
				for (int c = 0; c < 3; c++)
					dst[c] = least(255, (int)(sum[c] / total * 255 / alpha + 0.5));
				dst[3] = least(255, (int)(alpha + 0.5));
			}
		}
	}
	return 1;
}

/* row y of the w x h background: red, green, blue, and a soft light in the middle */
API int atlicon_background(uint8_t *row, size_t len, int w, int h, int y, int red, int green, int blue)
{
	if (w < 2 || h < 2 || !fits(w, 1, len))
		return 0;
	const int cx = w / 2, cy = h / 2;
	const double dy = (y - cy) / (double)cy;
	for (int x = 0; x < w; x += 8) {
		double dx = (x - cx) / (double)cx, k = higher(0, 1 - (dx * dx * 0.6 + dy * dy));
		int r = least(255, (int)(red + 10 * k)), g = least(255, (int)(green + 12 * k)), b = least(255, (int)(blue + 16 * k));
		for (int i = x; i < x + 8 && i < w; i++, row += 4) {
			row[0] = r;
			row[1] = g;
			row[2] = b;
			row[3] = 255;
		}
	}
	return 1;
}

/* n pixels of src from pixel `from` on, over the opaque pixels of dst from pixel `to` on */
API int atlicon_over(uint8_t *dst, size_t dst_len, int to, const uint8_t *src, size_t src_len, int from, int n)
{
	if (to < 0 || from < 0 || n < 0 || (uint64_t)to + n > dst_len / 4 || (uint64_t)from + n > src_len / 4)
		return 0;
	dst += (size_t)to * 4;
	src += (size_t)from * 4;
	for (; n; n--, dst += 4, src += 4)
		for (int c = 0; c < 3; c++)
			dst[c] = (src[c] * src[3] + dst[c] * (255 - src[3])) / 255;
	return 1;
}
