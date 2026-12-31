/* Starfish backend of atlvdec (sf.c): LG's StarfishMediaAPIs (libplayerAPIs.so.1), the buffer-feed media pipeline
 * LG's own apps use. Used in ahead mode (proto.h): ATL feeds AUs with their content pts as soon as the app queues
 * them, the pipeline presents them by pts on its own clock (declared frame rate, no low-delay mode), and sf.c keeps
 * that clock on the app's due times (AVD_DUE). Single-threaded API (atlvdec's main loop); the library's event
 * callback runs on its own thread and only touches sf.c's locked state. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "proto.h"

int sf_available(int acb, char *why, size_t n);           /* libplayerAPIs + entry points (cached); 0 = usable */
const char *sf_codecs(void);                     /* "h264 hevc vp9 av1" (what this TV's decoder reports) */
int sf_limit(uint32_t codec, int *w, int *h, int *fps); /* 1: the TV's decoder for it is known, and its largest size */
int sf_has_hdr(void);                            /* setHdrInfo is there (HDR10/HLG metadata reaches the pipeline) */
int sf_codec_ok(uint32_t codec);                 /* the codec can go to Starfish on this TV */
/* load for this stream; window_id = exported window or NULL for ACB (webOS 3, 4). 0 ok, else msg says why */
int sf_need_fresh(void);                          /* a pipeline was built in this process: the next needs a fresh one */
int sf_open(const struct avd_open *o, const char *window_id, char *msg, size_t n);
int sf_is_loaded(void);
int sf_load_failed(void);                        /* the Load that waited for the audio track, or a trial (caps.h), failed (until sf_unload) */
int sf_same_stream(const struct avd_open *o);    /* loaded with this codec, and this size or one it takes (linger reuse) */
void sf_reuse(const struct avd_open *o);         /* a new client takes over the loaded pipeline: splice + hold */
int sf_resize_failed(void);                      /* the loaded pipeline showed nothing of the new size it was reused for */
void sf_behind(void); /* the frames that follow start before the one the app shows now */
int sf_kept(int i, const void **buf, uint32_t *len, int64_t *pts_us); /* the AUs of that size fed so far: 0 past the last */
int sf_area_now(int a[4]);                       /* the video's area; 0: hidden */
int sf_feed(const void *buf, uint32_t len, int64_t pts_us); /* 0 accepted, 1 full (retry later), -1 error */
void sf_due(int64_t due_ns, int64_t pts_us);     /* the app released frame pts_us for due_ns (0: not rendered) */
void sf_flush(void);                             /* seek: hold the clock, splice the timeline */
void sf_hold(void);                              /* the app closed or replaced its codec (Mode A: sf_flush) */
void sf_end_of_stream(void);
void sf_unload(void);
void sf_area(int x, int y, int w, int h);        /* 1920x1080 plane coordinates */
void sf_tick(void);                              /* main loop: scheduled Play, pause watchdog, stats */
int sf_wait_ms(void);                            /* poll timeout sf_tick needs (-1: none) */
/* Mode B (proto.h): the app's audio in the video's pipeline */
void sf_audio_clock_file(const char *path);      /* the clock page ATL reads (<socket>.clock) */
int sf_audio_open(const struct avd_aopen *a, char *msg, size_t n); /* 0: this track's audio goes to the pipeline */
void sf_audio_feed(const void *buf, uint32_t len);
void sf_audio_play(void);
void sf_audio_pause(void);
void sf_audio_flush(void);
void sf_audio_close(void);                       /* the track's connection ended */
int sf_is_mode_b(void);                          /* loaded (or waiting to load) with the app's audio */
int sf_audio_alive(void);                        /* the attached track still has a pipeline (else atlvdec drops it) */
