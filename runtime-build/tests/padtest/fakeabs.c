/* LD_PRELOAD for padtest: EVIOCGABS on a FIFO answers as an Xbox pad (triggers at rest on Z and RZ); event8 has not reported yet. */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <linux/input.h>
int ioctl(int fd, unsigned long req, ...)
{
	va_list ap; va_start(ap, req); void *arg = va_arg(ap, void *); va_end(ap);
	unsigned nr = _IOC_NR(req);
	if (_IOC_TYPE(req) == 'E' && _IOC_DIR(req) == _IOC_READ && nr >= 0x40 && nr < 0x80) {
		char l[64], p[256] = ""; snprintf(l, sizeof l, "/proc/self/fd/%d", fd); readlink(l, p, sizeof p - 1);
		if (strstr(p, "event8")) { *(struct input_absinfo *)arg = (struct input_absinfo){0, 0, 255, 0, 0, 0}; return 0; } /* before the first report */
		if (strstr(p, "event4")) {
			struct input_absinfo a = {0, -32768, 32767, 16, 128, 0};
			if (nr - 0x40 == ABS_Z || nr - 0x40 == ABS_RZ) a = (struct input_absinfo){0, 0, 255, 0, 0, 0};
			if (nr - 0x40 >= ABS_HAT0X) a = (struct input_absinfo){0, -1, 1, 0, 0, 0};
			memcpy(arg, &a, sizeof a); return 0;
		}
	}
	if (_IOC_TYPE(req) == 'E' && _IOC_NR(req) == 0x80) { struct ff_effect *e = arg; fprintf(stderr, "PT fake rumble %d ms strong %x\n", e->replay.length, e->u.rumble.strong_magnitude); e->id = 5; return 0; }
	return syscall(SYS_ioctl, fd, req, arg);
}
