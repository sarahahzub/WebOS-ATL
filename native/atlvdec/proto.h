/* atlvdec wire protocol (ATL 64-bit <-> atlvdec 32-bit), unix stream socket, little-endian.
 * Same layout on armhf and aarch64 (explicit sizes, pts_us aligned at offset 8).
 *
 * Two feeding modes, chosen by the helper's OPEN reply:
 *   NDL / release-time (protocol 1, every helper): ATL sends an AU when the app releases the frame that needs it
 *     (MediaCodec.releaseOutputBuffer), preceded by AVD_DUE; the helper shows it at once (NDL low-delay mode).
 *   Starfish / ahead (protocol 2, reply message contains " ahead"): ATL sends every AU as soon as the app queues it
 *     (FEED with its content pts) and only AVD_DUE (due time + the frame's pts in the header) on release; the
 *     helper's decoder schedules frames by pts on its own clock and the helper keeps that clock on the app's due
 *     times. ATL asks for it with avd_open.flags AVD_OPEN_AHEAD; an old helper ignores the extra OPEN bytes and
 *     replies "ok" (release-time mode), an old ATL sends a 12-byte OPEN and gets release-time mode. */
#pragma once
#include <stdint.h>

struct avd_hdr {
	uint32_t type;
	uint32_t len; /* payload bytes following the header */
	int64_t pts_us;
};

enum {
	AVD_OPEN = 1,   /* ATL->helper: struct avd_open (12 bytes in protocol 1, sizeof(struct avd_open) in 2); reply AVD_RESULT */
	AVD_FEED = 2,   /* ATL->helper: one access unit (Annex-B for H.264/HEVC, one frame for VP9/AV1); hdr.pts_us = its pts */
	AVD_AREA = 3,   /* ATL->helper: struct avd_area (1920x1080 plane coordinates) */
	AVD_FLUSH = 4,  /* ATL->helper: seek (NDL: unload + reload; Starfish: the timeline is spliced, nothing reloads) */
	AVD_CLOSE = 5,  /* ATL->helper: stream ends */
	AVD_DUE = 6,    /* ATL->helper: int64 CLOCK_MONOTONIC ns at which the released frame should be on screen (0 = not
	                   rendered / no time); MediaCodec.releaseOutputBuffer(index, releaseTimeNs), ExoPlayer releases up to
	                   50 ms early. hdr.pts_us = that frame's pts in ahead mode (0 in release-time mode) */
	AVD_HELLO = 8,  /* ATL->helper (protocol 2): capability query, reply AVD_RESULT msg "atlvdec 2 <backend> <codecs...>".
	                   A protocol-1 helper does not reply: ATL waits at most ~300 ms, and only sends it for VP9 */
	/* Mode B, on the audio socket (<socket>.a): */
	AVD_AOPEN = 9,   /* ATL->helper: struct avd_aopen; reply AVD_RESULT "ok gen <n>", or status < 0 (the track stays on ALSA) */
	AVD_AFEED = 10,  /* ATL->helper: PCM S16LE, interleaved, whole frames; hdr.pts_us = the track's position of the first */
	AVD_APLAY = 11,  /* AudioTrack.play() */
	AVD_APAUSE = 12, /* AudioTrack.pause() */
	AVD_AFLUSH = 13, /* AudioTrack.flush(): queued audio dropped, the position starts again at 0 in generation + 1 */
	AVD_RESULT = 16, /* helper->ATL: struct avd_result. Without a question before it: the TV's player failed after the OPEN,
	                  * the helper hangs up and ATL decodes the rest in software */
	AVD_EVENT = 17,  /* helper->ATL: int32 kind (async, informational) */
};

/* MPEG-2 (5) and VP8 (6): Starfish only (NDL takes neither); listed in the HELLO reply as "mpeg2" / "vp8" */
enum { AVD_CODEC_H264 = 1, AVD_CODEC_HEVC = 2, AVD_CODEC_VP9 = 3, AVD_CODEC_AV1 = 4, AVD_CODEC_MPEG2 = 5, AVD_CODEC_VP8 = 6 };
#define AVD_CODEC_MAX 6
/* avd_open.flags: AHEAD = ATL can feed ahead (sends AUs at queue time, pts on AVD_DUE); AUDIO = Mode B, the app's audio
 * may come to this stream's pipeline (a helper that takes it replies "... audio") */
enum { AVD_OPEN_AHEAD = 1, AVD_OPEN_AUDIO = 2 };

/* Protocol 1 stops after `height` (12 bytes). The rest is protocol 2; colour fields are ITU-T H.273 code points
 * (0 = unknown); HDR static metadata (SMPTE ST 2086 + CTA-861.3) as MediaFormat KEY_HDR_STATIC_INFO gives it. */
struct avd_open {
	uint32_t codec;
	uint32_t width;
	uint32_t height;
	/* protocol 2 */
	uint32_t flags;
	uint32_t fps_milli;  /* frame rate x 1000 (23976 = 23.976 fps), 0 = unknown */
	uint8_t transfer;    /* 1 BT.709, 16 PQ (HDR10), 18 HLG */
	uint8_t primaries;   /* 1 BT.709, 9 BT.2020 */
	uint8_t matrix;      /* 1 BT.709, 9 BT.2020 non-constant */
	uint8_t full_range;  /* 1 full, 0 limited / unknown */
	uint8_t has_mastering, has_light_level;
	uint8_t dolby_profile; /* HEVC with Dolby Vision that the TV is to show: its profile (5, 8); 0 = none */
	uint8_t pad;
	uint16_t primaries_xy[3][2]; /* R, G, B chromaticity in 0.00002 units */
	uint16_t white_xy[2];
	uint32_t max_luminance;      /* cd/m2 */
	uint32_t min_luminance;      /* 0.0001 cd/m2 */
	uint16_t max_cll, max_fall;  /* cd/m2 */
	/* protocol 3 (optional, ignored by protocol-2 helpers): DRM descriptor for this stream.
	 * drm_flags 0 = clear; AVD_DRM_SECURE_PIPELINE = samples carry SVP metadata for the secure
	 * decoder path configured with drm_type + svp_version (e.g. WIDEVINE_MODULAR, 30). */
	uint32_t drm_flags;
	char drm_type[48];
	uint32_t svp_version;
	uint32_t drm_reserved;
};

/* avd_open.drm_flags */
enum { AVD_DRM_SECURE_PIPELINE = 1u };

#define AVD_OPEN_V1_LEN 12u

struct avd_area {
	int32_t x, y, w, h;
};

struct avd_result {
	int32_t status; /* 0 = ok */
	char msg[60];
};

/* Mode B: the app's media audio goes into the video's Starfish pipeline (esData 2) and the AudioTrack's position is read
 * from that pipeline's clock, so picture and sound come from one clock as on Android. The helper loads the pipeline
 * when the audio track arrives (without one: video only, Mode A, once the app shows frames in a row or after
 * ATLVDEC_SF_PAIR_MS). One AudioTrack at a time
 * connects to <socket>.a; others stay on ALSA. The clock is in <socket>.clock, written by the helper and mapped
 * read-only by ATL: a seqlock (seq odd while written; read until seq is even and the same before and after). */
struct avd_aopen {
	uint32_t rate;     /* Hz */
	uint32_t channels; /* 1 or 2 */
	uint32_t encoding; /* 1 = PCM 16-bit */
	uint32_t flags;
};

struct avd_aclock {
	uint32_t seq;
	uint32_t gen;     /* the track's generation (AOPEN reply, +1 per AFLUSH): another generation's values are not its own */
	uint32_t state;   /* 1 running: position = (now - zero_ns) / 1000 us; else stopped at pos_us */
	uint32_t pad;
	int64_t pos_us;   /* how much of this generation has played (us) */
	int64_t zero_ns;  /* CLOCK_MONOTONIC ns at which this generation's first frame plays (running) */
};

#define AVD_MAX_PAYLOAD (16u << 20)

_Static_assert(sizeof(struct avd_hdr) == 16, "avd_hdr layout");
_Static_assert(sizeof(struct avd_open) == 116, "avd_open layout");
_Static_assert(sizeof(struct avd_result) == 64, "avd_result layout");
_Static_assert(sizeof(struct avd_aopen) == 16, "avd_aopen layout");
_Static_assert(sizeof(struct avd_aclock) == 32, "avd_aclock layout");
