/* condtest: the timed condition waits of libpthread_bio.so (32-bit) last until their time, wake once, and a signal ends
 * them, also on a cond made with CLOCK_MONOTONIC. Linked against the runtime's own libpthread_bio.so.0:
 *   arm-linux-gnueabi-gcc -O2 -o condtest condtest.c <rt>/atl/lib/libpthread_bio.so.0 -lpthread */
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

typedef struct { long s, ns; } bionic_timespec; // 32-bit
typedef int wait_fn(void *, void *, const bionic_timespec *);
wait_fn bionic_pthread_cond_timedwait, bionic_pthread_cond_timedwait_monotonic, bionic_pthread_cond_timedwait_monotonic_np;
wait_fn bionic_pthread_cond_timedwait_relative_np;
int bionic_pthread_cond_signal(void *), bionic_pthread_mutex_lock(void *), bionic_pthread_mutex_unlock(void *);
int bionic_pthread_condattr_init(void *), bionic_pthread_condattr_setclock(void *, clockid_t), bionic_pthread_cond_init(void *, void *);

static int cond[8], mutex[8], signalled, bad;
static long condattr;
static const char *checked;

static double now(clockid_t c)
{
	struct timespec t;
	clock_gettime(c, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

static void *signaller(void *a)
{
	usleep(100000);
	bionic_pthread_mutex_lock(mutex);
	signalled = 1;
	bionic_pthread_cond_signal(cond);
	bionic_pthread_mutex_unlock(mutex);
	return a;
}

static void never_ends(int sig)
{
	printf("FAIL %s: still waiting after 5 s\n", checked);
	fflush(stdout);
	_exit(1);
}

static void check(const char *name, wait_fn *wait, clockid_t clock, int relative)
{
	for (int with_signal = 0; with_signal < 2; with_signal++) {
		double start = now(CLOCK_MONOTONIC), end = (relative ? 0 : now(clock)) + 0.5, want = with_signal ? 0.1 : 0.5, took;
		bionic_timespec t = {(long)end, (long)((end - (long)end) * 1e9)};
		int r = 0, wakes = 0;
		pthread_t thread;
		signalled = 0;
		checked = name;
		alarm(5);
		if (with_signal)
			pthread_create(&thread, NULL, signaller, NULL);
		bionic_pthread_mutex_lock(mutex);
		while (!signalled && now(CLOCK_MONOTONIC) - start < 0.499) {
			r = wait(cond, mutex, &t);
			wakes++;
		}
		bionic_pthread_mutex_unlock(mutex);
		took = now(CLOCK_MONOTONIC) - start;
		if (with_signal)
			pthread_join(thread, NULL);
		int ok = wakes == 1 && r == (with_signal ? 0 : ETIMEDOUT) && took > want - 0.01 && took < want + 0.2;
		printf("%s %s, %s: %d wakes in %.3f s, answer %d\n", ok ? "PASS" : "FAIL", name, with_signal ? "signal" : "no signal", wakes, took, r);
		bad += !ok;
	}
}

int main(void)
{
	signal(SIGALRM, never_ends);
	check("timedwait", bionic_pthread_cond_timedwait, CLOCK_REALTIME, 0);
	check("timedwait_relative_np", bionic_pthread_cond_timedwait_relative_np, CLOCK_MONOTONIC, 1);
	check("timedwait_monotonic", bionic_pthread_cond_timedwait_monotonic, CLOCK_MONOTONIC, 0);
	check("timedwait_monotonic_np", bionic_pthread_cond_timedwait_monotonic_np, CLOCK_MONOTONIC, 0);
	bionic_pthread_condattr_init(&condattr);
	bionic_pthread_condattr_setclock(&condattr, CLOCK_MONOTONIC);
	bionic_pthread_cond_init(cond, &condattr);
	check("timedwait, monotonic cond", bionic_pthread_cond_timedwait, CLOCK_MONOTONIC, 0);
	check("timedwait_monotonic, monotonic cond", bionic_pthread_cond_timedwait_monotonic, CLOCK_MONOTONIC, 0);
	check("timedwait_monotonic_np, monotonic cond", bionic_pthread_cond_timedwait_monotonic_np, CLOCK_MONOTONIC, 0);
	check("timedwait_relative_np, monotonic cond", bionic_pthread_cond_timedwait_relative_np, CLOCK_MONOTONIC, 1);
	return bad != 0;
}
