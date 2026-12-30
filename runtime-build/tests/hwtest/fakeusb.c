/* LD_PRELOAD for hwtest: a USB device from the root helper (a plain file) answers usbfs's ioctls: interface 0 has a
 * driver, control and bulk IN give a pattern, a queued transfer ends at once. */
#undef _FILE_OFFSET_BITS /* both names of ioctl are defined here */
#undef _TIME_BITS
#define _GNU_SOURCE
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <linux/usbdevice_fs.h>
int ioctl(int fd, unsigned long req, ...)
{
	va_list ap; va_start(ap, req); void *arg = va_arg(ap, void *); va_end(ap);
	char l[64], p[256] = ""; snprintf(l, sizeof l, "/proc/self/fd/%d", fd);
	static int driver = 1; static struct usbdevfs_urb *urb;
	if (_IOC_TYPE(req) != 'U' || readlink(l, p, sizeof p - 1) < 0 || !strstr(p, "/dev/bus/usb/")) return syscall(SYS_ioctl, fd, req, arg);
	switch (req) {
	case USBDEVFS_IOCTL: driver = ((struct usbdevfs_ioctl *)arg)->ioctl_code == USBDEVFS_CONNECT; return 0;
	case USBDEVFS_CLAIMINTERFACE: return driver ? (errno = EBUSY, -1) : 0;
	case USBDEVFS_RELEASEINTERFACE: case USBDEVFS_SETINTERFACE: return 0;
	case USBDEVFS_CONTROL: { struct usbdevfs_ctrltransfer *c = arg; memset(c->data, c->bRequest, c->wLength); return c->wLength; }
	case USBDEVFS_BULK: { struct usbdevfs_bulktransfer *b = arg; if (b->ep & 0x80) memset(b->data, b->ep, 3); return b->ep & 0x80 ? 3 : (int)b->len; }
	case USBDEVFS_SUBMITURB: urb = arg; if (urb->endpoint & 0x80) memset(urb->buffer, 7, urb->actual_length = 5); else urb->actual_length = urb->buffer_length; return 0;
	case USBDEVFS_REAPURBNDELAY: if (!urb) return errno = EAGAIN, -1; *(void **)arg = urb; urb = NULL; return 0;
	}
	return errno = ENOTTY, -1;
}
/* the name on 32-bit systems with 64-bit time */
int __ioctl_time64(int fd, unsigned long req, ...) __attribute__((alias("ioctl")));
