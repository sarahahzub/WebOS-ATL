/* tv32 Mode B: an AudioTrack whose audio goes into the hardware video's Starfish pipeline (atlvdec, proto.h).
 * Plain C (no JNI) so atlvdec's bench test (native/atlvdec/avbtest.py) drives this same code. */
#pragma once
#include <stdint.h>

struct atl_avb;

/* MediaCodec: a hardware video stream whose helper takes the app's audio is open (on) / closed; sock = its socket */
void atl_avb_video(const char *sock, int on);
/* ATL_AV_MODE=B: whether MediaCodec asks the helper for Mode B */
int atl_avb_wanted(void);
/* whether such a video is open now */
int atl_avb_video_open(void);
/* a media track (16-bit PCM, mono or stereo) while such a video is open: NULL if it stays on ALSA */
struct atl_avb *atl_avb_open(int rate, int channels, int buffer_frames);
/* the same for AC-3 (encoding 5) or E-AC-3 (6), 1-8 channels; encoding 1 is atl_avb_open's PCM */
struct atl_avb *atl_avb_open_enc(int rate, int channels, int encoding, int buffer_frames);
/* AC-3 / E-AC-3 sync frames: bytes taken (whole frames; the position counts their samples), -1 helper gone, -2 no frame */
int atl_avb_write_encoded(struct atl_avb *a, const uint8_t *data, int len, int nonblocking);
/* frames taken (fewer, or 0, without room when nonblocking; blocking waits for room), -1 when the helper is gone */
int atl_avb_write(struct atl_avb *a, const int16_t *pcm, int frames, float volume, int nonblocking);
/* frames written and not played yet (as snd_pcm_delay): written - the position the pipeline's clock gives */
long atl_avb_delay(struct atl_avb *a);
void atl_avb_play(struct atl_avb *a);
void atl_avb_pause(struct atl_avb *a);
void atl_avb_flush(struct atl_avb *a); /* dropped what was queued, the position starts again at 0 */
int atl_avb_broken(struct atl_avb *a);
long long atl_avb_written(struct atl_avb *a); /* frames written since the last flush */
void atl_avb_close(struct atl_avb *a);
