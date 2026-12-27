/* malloctest: bionic_malloc/calloc/realloc of libc_bio.so (32-bit): blocks of 16 bytes and more are divisible by 16, as
 * on Android, keep their contents, and calloc clears them. The bytes behind a block up to the next multiple of 16 (8 for
 * the smallest) belong to it, too: every block is written up to there. Linked against the runtime's own libc_bio.so.0:
 *   arm-linux-gnueabi-gcc -O2 -o malloctest malloctest.c <rt>/atl/lib/libc_bio.so.0 -lpthread
 * "malloctest speed" compares the time with glibc's functions. */
#include <malloc.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

void *bionic_malloc(size_t), *bionic_calloc(size_t, size_t), *bionic_realloc(void *, size_t);
void *bionic_reallocarray(void *, size_t, size_t);
#define N 512
static int bad;
#define CHECK(c, ...) do { if (!(c) && __sync_fetch_and_add(&bad, 1) < 10) { printf("FAIL " __VA_ARGS__); puts(""); } } while (0)

static unsigned rnd(unsigned *s) { *s ^= *s << 13; *s ^= *s >> 17; return *s ^= *s << 5; }
static size_t pick(unsigned *s)
{
	unsigned r = rnd(s) % 100;
	return r < 60 ? rnd(s) % 200 : r < 90 ? rnd(s) % 5000 : r < 99 ? rnd(s) % 100000 : rnd(s) % 1500000;
}

static void *worker(void *arg)
{
	unsigned s = 77777 * (1 + (unsigned)(uintptr_t)arg);
	struct { unsigned char *p; size_t n; unsigned char v; } b[N] = {0};
	for (int i = 0; i < 150000; i++) {
		int k = rnd(&s) % N, op = rnd(&s) % 4;
		size_t n = pick(&s);
		/* blocks of glibc's own in between, freed in another order */
		void *own = malloc(rnd(&s) % 300);
		if (op == 0 || !b[k].p) {
			free(b[k].p);
			b[k].p = bionic_malloc(n);
		} else if (op == 1) {
			free(b[k].p);
			b[k].p = bionic_calloc(n / 4 + 1, 4);
			n = (n / 4 + 1) * 4;
			for (size_t j = 0; j < n; j += 1 + j / 64)
				CHECK(!b[k].p[j], "calloc(%zu) not zero at %zu", n, j);
		} else if (op == 2) {
			size_t m = n < b[k].n ? n : b[k].n;
			if (!n) n = 1;
			b[k].p = i & 1 ? bionic_realloc(b[k].p, n) : bionic_reallocarray(b[k].p, 1, n);
			for (size_t j = 0; j < m; j += 1 + j / 64)
				CHECK(b[k].p[j] == b[k].v, "realloc(%zu -> %zu) lost byte %zu", b[k].n, n, j);
		} else {
			free(b[k].p);
			b[k].p = NULL; b[k].n = 0;
			free(own);
			continue;
		}
		free(own);
		CHECK(b[k].p, "no memory for %zu", n);
		CHECK(n < 16 || !((uintptr_t)b[k].p & 15), "%p for %zu bytes (op %d)", (void *)b[k].p, n, op);
		size_t room = n <= 8 ? 8 : (n + 15) & ~(size_t)15;
		CHECK(malloc_usable_size(b[k].p) >= room, "usable size of %zu bytes below %zu", n, room);
		b[k].n = n; b[k].v = (unsigned char)rnd(&s);
		memset(b[k].p, b[k].v, malloc_usable_size(b[k].p) >= room ? room : n);
	}
	for (int k = 0; k < N; k++) free(b[k].p);
	return NULL;
}

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static double churn(void *(*m)(size_t), size_t max, int count)
{
	static void *p[N];
	unsigned s = 4242;
	double t = now();
	for (int i = 0; i < count; i++) { int k = rnd(&s) % N; free(p[k]); p[k] = m(1 + rnd(&s) % max); *(char *)p[k] = 1; }
	t = now() - t;
	for (int k = 0; k < N; k++) { free(p[k]); p[k] = NULL; }
	return t * 1e6 / count;
}
static double grow(void *(*r)(void *, size_t))
{
	double t = now();
	for (int i = 0; i < 40; i++) { char *p = NULL; for (size_t n = 32; n < 4000000; n += n / 2) { p = r(p, n); p[n - 1] = 1; } free(p); }
	return (now() - t) * 1e3 / 40;
}
static long rss(void) { long a = 0, b = 0; FILE *f = fopen("/proc/self/statm", "r"); if (fscanf(f, "%ld %ld", &a, &b) != 2) b = 0; fclose(f); return b * sysconf(_SC_PAGESIZE) / 1024; }

int main(int argc, char **argv)
{
	if (argc > 1 && !strcmp(argv[1], "speed")) {
		size_t max[] = {64, 512, 4096, 60000};
		for (int i = 0; i < 4; i++) printf("up to %5zu bytes: glibc %6.0f ns, bionic_ %6.0f ns\n", max[i], churn(malloc, max[i], 1000000 / (1 + i * 2)), churn(bionic_malloc, max[i], 1000000 / (1 + i * 2)));
		printf("growing to 4 MB: glibc %.0f us, bionic_ %.0f us\n", grow(realloc), grow(bionic_realloc));
		return 0;
	}
	pthread_t t[4];
	for (long i = 0; i < 4; i++) pthread_create(&t[i], NULL, worker, (void *)i);
	for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);
	CHECK(!bionic_calloc(0x10000, 0x10001), "calloc overflow not refused");
	long r = rss(); void *big = bionic_calloc(1, 64 << 20); long g = rss() - r;
	CHECK(big && g < 1024, "an untouched 64 MB calloc took %ld KB", g);
	free(big);
	printf("%s\n", bad ? "FAIL" : "PASS");
	return bad != 0;
}
