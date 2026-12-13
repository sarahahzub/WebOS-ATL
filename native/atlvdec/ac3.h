/* SPDX-License-Identifier: GPL-3.0-or-later
 * AC-3 and E-AC-3 sync frames (ETSI TS 102 366): the size of the frame at p and the PCM samples it holds. Used by
 * atlvdec (sf.c) and by ATL's Mode B track (atl_avb.c), which count the same samples for the track's position. */
#ifndef ATL_AC3_H
#define ATL_AC3_H
#include <stddef.h>
#include <stdint.h>

/* frame size in 16-bit words by frmsizecod, for 48, 44.1 and 32 kHz (fscod 0, 1, 2) */
static const uint16_t ac3_words[3][38] = {
	{64, 64, 80, 80, 96, 96, 112, 112, 128, 128, 160, 160, 192, 192, 224, 224, 256, 256, 320, 320, 384, 384, 448, 448,
	 512, 512, 640, 640, 768, 768, 896, 896, 1024, 1024, 1152, 1152, 1280, 1280},
	{69, 70, 87, 88, 104, 105, 121, 122, 139, 140, 174, 175, 208, 209, 243, 244, 278, 279, 348, 349, 417, 418, 487, 488,
	 557, 558, 696, 697, 835, 836, 975, 976, 1114, 1115, 1253, 1254, 1393, 1394},
	{96, 96, 120, 120, 144, 144, 168, 168, 192, 192, 240, 240, 288, 288, 336, 336, 384, 384, 480, 480, 576, 576, 672, 672,
	 768, 768, 960, 960, 1152, 1152, 1344, 1344, 1536, 1536, 1728, 1728, 1920, 1920},
};

/* 0 and *bytes / *samples for a frame at p (a dependent E-AC-3 substream: 0 samples, it belongs to the frame before);
 * -1 if p holds no whole frame */
static inline int ac3_frame(const uint8_t *p, size_t n, uint32_t *bytes, uint32_t *samples)
{
	if (n < 6 || p[0] != 0x0B || p[1] != 0x77)
		return -1;
	unsigned bsid = p[5] >> 3, fscod = p[4] >> 6;
	if (bsid <= 10) {
		unsigned code = p[4] & 0x3F;
		if (fscod == 3 || code >= 38)
			return -1;
		*bytes = ac3_words[fscod][code] * 2u;
		*samples = 1536;
	} else if (bsid <= 16) {
		static const unsigned blocks[4] = {1, 2, 3, 6};
		*bytes = ((((unsigned)p[2] & 7) << 8 | p[3]) + 1) * 2u;
		*samples = (p[2] >> 6) == 1 ? 0 : (fscod == 3 ? 6 : blocks[(p[4] >> 4) & 3]) * 256u;
	} else {
		return -1;
	}
	return *bytes <= n ? 0 : -1;
}

/* the samples in a run of whole frames, or -1 if it is not one */
static inline int64_t ac3_samples(const uint8_t *p, size_t n)
{
	int64_t s = 0;
	while (n) {
		uint32_t b, k;
		if (ac3_frame(p, n, &b, &k))
			return -1;
		s += k;
		p += b;
		n -= b;
	}
	return s;
}
#endif
