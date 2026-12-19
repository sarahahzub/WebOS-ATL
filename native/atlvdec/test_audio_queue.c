/* Compile separately with -Wl,--wrap=realloc. No Starfish library needed. */
#include "sf.c"
#include <assert.h>

static int fail_next;
void *__real_realloc(void *, size_t);
void *__wrap_realloc(void *p, size_t n)
{
	if (!fail_next)
		return __real_realloc(p, n);
	fail_next = 0;
	return NULL;
}

void avd_log(const char *fmt, ...)
{
	(void)fmt;
}

int main(void)
{
	a_attached = mode_b = a_enc = 1;
	a_ch = 2;
	for (int i = 0; i < 64; i++)
		sf_audio_feed("test", 4);
	struct achunk *before = aq;
	fail_next = 1;
	sf_audio_feed("drop", 4);
	assert(aq == before && aq_n == 64 && aq_cap == 64 && aq_bytes == 256);
	assert(ast.dropped == 1 && a_frames == 65);
	sf_audio_feed("next", 4);
	assert(aq_n == 65 && aq_bytes == 260 && a_frames == 66);
	assert(!memcmp(aq[0].p, "test", 4) && !memcmp(aq[64].p, "next", 4));
	while (aq_n)
		aq_pop();
	free(aq);
	puts("Audio queue allocation failure and retry passed");
}
