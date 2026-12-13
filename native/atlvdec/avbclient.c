/* Bench client for Mode B (avbtest.py): ATL's AudioTrack side (atl_avb.c, the same file as ATL's
 * src/api-impl-jni/audio/atl_avb.c) driven by one-line commands on stdin, one reply line each:
 *   V <socket>              a Mode B video stream is open on <socket> (MediaCodec)
 *   O <rate> <ch> <frames> [<encoding>]  open a track (encoding 1 PCM, 5 AC-3, 6 E-AC-3)  -> ok | no
 *   W <frames> <first>      write PCM, non-blocking; sample value 0x7000 (first channel) where (first + i) % rate
 *                           == 0, i.e. at the start of every second of content, else silence -> frames taken;
 *                           AC-3 / E-AC-3: one fake sync frame of 1536 samples (512 bytes) whose bytes 8..15 hold
 *                           <first>, the stub's marker -> samples taken
 *   D                       -> "<written> <delay>" (position = written - delay, as ATL's getPlaybackHeadPosition)
 *   P | S | F | C           play | pause | flush | close */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#include "atl_avb.h"

int main(void)
{
	char line[256];
	struct atl_avb *a = NULL;
	int rate = 48000, ch = 2, enc = 1;
	static int16_t buf[48000 * 2];
	setvbuf(stdout, NULL, _IOLBF, 0);
	setenv("ATL_AV_MODE", "B", 0);
	while (fgets(line, sizeof(line), stdin)) {
		char sock[200];
		int r, c, f;
		long long first;
		switch (line[0]) {
			case 'V':
				if (sscanf(line + 2, "%199s", sock) == 1)
					atl_avb_video(sock, 1);
				puts("ok");
				break;
			case 'O':
				enc = 1;
				if (sscanf(line + 2, "%d %d %d %d", &r, &c, &f, &enc) >= 3) {
					a = atl_avb_open_enc(r, c, enc, f);
					rate = r, ch = c;
				}
				puts(a ? "ok" : "no");
				break;
			case 'W':
				if (!a || sscanf(line + 2, "%d %lld", &f, &first) != 2 || f > 48000) {
					puts("-1");
					break;
				}
				if (enc != 1) { /* AC-3 (bsid 8) at 48 kHz, frmsizecod 16: 256 words; E-AC-3 (bsid 16): 6 blocks, 256 words */
					uint8_t fr[512] = {0x0B, 0x77};
					if (enc == 5) {
						fr[4] = 16, fr[5] = 8 << 3;
					} else {
						fr[2] = (255 >> 8) & 7, fr[3] = 255, fr[4] = 3 << 4, fr[5] = 16 << 3;
					}
					memcpy(fr + 8, &first, 8);
					int k = atl_avb_write_encoded(a, fr, sizeof(fr), 1);
					printf("%d\n", k == (int)sizeof(fr) ? 1536 : k < 0 ? k : 0);
					break;
				}
				memset(buf, 0, (size_t)f * ch * sizeof(int16_t));
				for (int i = 0; i < f; i++)
					if ((first + i) % rate == 0)
						buf[i * ch] = 0x7000;
				printf("%d\n", atl_avb_write(a, buf, f, 1.f, 1));
				break;
			case 'D':
				if (a)
					printf("%lld %ld\n", atl_avb_written(a), atl_avb_delay(a));
				else
					puts("0 0");
				break;
			case 'P': if (a) atl_avb_play(a); puts("ok"); break;
			case 'S': if (a) atl_avb_pause(a); puts("ok"); break;
			case 'F': if (a) atl_avb_flush(a); puts("ok"); break;
			case 'C': atl_avb_close(a); a = NULL; puts("ok"); break;
			default: puts("?");
		}
	}
	return 0;
}
