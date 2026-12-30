/* SPDX-License-Identifier: GPL-3.0-or-later */
/* rootd.c: what root adds on a rooted TV, for one app while it runs (bin/run --rootd <socket> <uid> <pid> <usb>). The launcher
 * starts it through Homebrew Channel (luna://org.webosbrew.hbchannel.service/exec); on a TV without root it never runs
 * and nothing changes.
 *   - Devices: webOS keeps /dev/bus/usb out of an app's jail and event nodes may be closed to its user. The app sends a
 *     path, root opens it and passes the descriptor back (runtime: src/api-impl-jni/device_open.c). Only game controllers
 *     (not keyboards or the remote) and, if the user turned "USB devices" on for the app (<usb> 1), USB
 *     devices that are no hubs, drives, keyboards or network and Bluetooth adapters; only to the app's own user.
 *   - Speed: the launcher and all it starts run at nice -5, and the CPU's and GPU's governor is "performance"; it is put back.
 * Nothing stays: it ends with the app, installs nothing and changes no file of the system. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/un.h>
#include <unistd.h>
#include <linux/input.h>

#include "rootd.h"

#ifndef ROOTD_SYS
#define ROOTD_SYS "/sys/dev/char"
#endif
#ifndef ROOTD_CPU
#define ROOTD_CPU "{/sys/devices/system/cpu/cpu[0-9]*/cpufreq/scaling_governor,/sys/class/devfreq/*{mali,gpu}*/governor}"
#endif

static int usb_on;
static volatile sig_atomic_t stop;
static void on_stop(int s) { (void)s; stop = 1; }

/* a game controller: it has a button of BTN_JOYSTICK..BTN_THUMBR, and no KEY_A: a keyboard, and LG's own nodes (the remote
 * "LGE RCU"), which claim every key there is */
static int is_pad(int fd)
{
	unsigned char k[KEY_CNT / 8 + 1] = {0};
	if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(k)), k) < 0)
		return 0;
	if (k[KEY_A / 8] & 1 << KEY_A % 8)
		return 0;
	return k[BTN_JOYSTICK / 8] | k[BTN_JOYSTICK / 8 + 1] | k[BTN_GAMEPAD / 8] | k[BTN_GAMEPAD / 8 + 1];
}

/* drives (raw writes under a mounted file system would destroy it), hubs, wireless */
static int class_closed(int c) { return c == 8 || c == 9 || c == 0xe0; }

/* a USB device an app may have. Not the TV's own Wi-Fi and Bluetooth, which is one too (OLED83C6: 043e:311c, interfaces
 * e0 e0 e0 ff): an app that takes it from its driver ends both. Others have only class ff: what the kernel made of
 * them tells. Not a keyboard: all that is typed. usbfs gives the descriptors as the file's content */
static int usb_ok(int fd, unsigned bus, unsigned dev)
{
	unsigned char d[4096];
	char net[128];
	glob_t g;
	ssize_t n = pread(fd, d, sizeof(d), 0);
	if (n < 18 || class_closed(d[4]))
		return 0;
	for (ssize_t i = 0; i + 1 < n && d[i] >= 2; i += d[i])
		if (d[i + 1] == 4 && i + 7 < n && (class_closed(d[i + 5]) || (d[i + 5] == 3 && d[i + 6] == 1 && d[i + 7] == 1)))
			return 0;
	snprintf(net, sizeof(net), ROOTD_SYS "/189:%u/*:*/{net,bluetooth}", (bus - 1) * 128 + dev - 1);
	int r = glob(net, GLOB_BRACE, NULL, &g);
	globfree(&g);
	return r == GLOB_NOMATCH;
}

static int open_device(const char *path)
{
	unsigned a, b;
	char want[40];
	int usb = 0;
	if (sscanf(path, "/dev/input/event%u", &a) == 1)
		snprintf(want, sizeof(want), "/dev/input/event%u", a);
	else if (usb_on && sscanf(path, "/dev/bus/usb/%3u/%3u", &a, &b) == 2)
		snprintf(want, sizeof(want), "/dev/bus/usb/%03u/%03u", a, b), usb = 1;
	else
		return -EACCES;
	if (strcmp(path, want)) /* nothing before, after or in between */
		return -EACCES;
	int fd = open(path, O_RDWR | O_CLOEXEC | O_NOFOLLOW);
	if (fd < 0)
		return -errno;
#ifndef ROOTD_TEST
	struct stat st;
	int ok = !fstat(fd, &st) && S_ISCHR(st.st_mode) && major(st.st_rdev) == (usb ? 189 : 13);
#else
	int ok = 1;
#endif
	if (!ok || !(usb ? usb_ok(fd, a, b) : is_pad(fd))) {
		close(fd);
		return -EACCES;
	}
	return fd;
}

/* one request: a path (one packet); the reply is an int32, 0 with the descriptor or -errno */
static void serve(int c, uid_t uid)
{
	struct ucred cr;
	socklen_t l = sizeof(cr);
	struct timeval tv = {1, 0};
	char path[64];
	setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	if (getsockopt(c, SOL_SOCKET, SO_PEERCRED, &cr, &l) || cr.uid != uid)
		return;
	ssize_t n = recv(c, path, sizeof(path) - 1, 0);
	if (n <= 0)
		return;
	path[n] = 0;
	int fd = open_device(path), rc = fd < 0 ? fd : 0;
	struct iovec io = {&rc, sizeof(rc)};
	union { struct cmsghdr h; char b[CMSG_SPACE(sizeof(int))]; } u;
	memset(&u, 0, sizeof(u));
	struct msghdr m = {.msg_iov = &io, .msg_iovlen = 1};
	if (fd >= 0) {
		m.msg_control = u.b, m.msg_controllen = sizeof(u.b);
		struct cmsghdr *h = CMSG_FIRSTHDR(&m);
		h->cmsg_level = SOL_SOCKET, h->cmsg_type = SCM_RIGHTS, h->cmsg_len = CMSG_LEN(sizeof(int));
		memcpy(CMSG_DATA(h), &fd, sizeof(int));
	}
	sendmsg(c, &m, MSG_NOSIGNAL);
	if (fd >= 0)
		close(fd);
}

static int rw(const char *path, char *buf, size_t n, const char *val)
{
	int fd = open(path, val ? O_WRONLY : O_RDONLY);
	if (fd < 0)
		return -1;
	ssize_t k = val ? write(fd, val, strlen(val)) : read(fd, buf, n - 1);
	close(fd);
	if (!val && k >= 0)
		buf[k] = 0, buf[strcspn(buf, "\n")] = 0;
	return k > 0 ? 0 : -1;
}

/* Called every second: when an app opens before the last one has closed, that one's helper puts the governor back while
 * this app runs (TV 2026-12-24). It is then seen here for the first time as the TV's own, kept, and raised again. */
static struct { char path[96], was[32]; int no; } gov[16];
static int gov_n;
static void cpu_find(void)
{
	glob_t g;
	if (glob(ROOTD_CPU, GLOB_BRACE, NULL, &g))
		return;
	for (size_t i = 0; i < g.gl_pathc && gov_n < 16; i++)
		if (strlen(g.gl_pathv[i]) < sizeof(gov[0].path))
			strcpy(gov[gov_n++].path, g.gl_pathv[i]);
	globfree(&g);
}
static void cpu_fast(void)
{
	char was[32];
	for (int i = 0; i < gov_n; i++) {
		if (gov[i].no || rw(gov[i].path, was, sizeof(was), NULL) || !strcmp(was, "performance"))
			continue;
		if (rw(gov[i].path, NULL, 0, "performance"))
			gov[i].no = 1; /* it has no such governor (GPU of an OLED83C6: only simple_ondemand) */
		else
			strcpy(gov[i].was, was);
	}
}

int rootd_main(int argc, char **argv)
{
	struct sockaddr_un a = {.sun_family = AF_UNIX};
	if (argc != 6 || geteuid() != 0 || strlen(argv[2]) >= sizeof(a.sun_path))
		return 2; /* no root: Homebrew Channel is there, but not elevated */
	uid_t uid = (uid_t)strtoul(argv[3], NULL, 10);
	pid_t pid = (pid_t)atoi(argv[4]);
	usb_on = !strcmp(argv[5], "1");
	char proc[32];
	struct stat st;
	snprintf(proc, sizeof(proc), "/proc/%d", (int)pid);
	if (pid <= 1 || stat(proc, &st) || st.st_uid != uid)
		return 2;
	strcpy(a.sun_path, argv[2]);
	for (int i = 3; i < 1024; i++)
		close(i); /* Homebrew Channel's own sockets and files, inherited */
	struct sigaction sa = {.sa_handler = on_stop};
	sigaction(SIGTERM, &sa, NULL), sigaction(SIGINT, &sa, NULL), sigaction(SIGHUP, &sa, NULL);
	int s = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
	if (s < 0)
		return 1;
	setpriority(PRIO_PROCESS, (id_t)pid, -5); /* before the socket is there: the launcher waits for it, its children inherit */
	cpu_find(), cpu_fast();
	unlink(a.sun_path);
	umask(0); /* who asks is checked in serve() */
	setsid(); /* not stopped with Homebrew Channel's service */
	struct stat mine = {0};
	int rc = bind(s, (struct sockaddr *)&a, sizeof(a)) || listen(s, 8);
	lstat(a.sun_path, &mine);
	while (!rc && !stop && !stat(proc, &st) && st.st_uid == uid) {
		struct pollfd p = {s, POLLIN, 0};
		int c = poll(&p, 1, 1000) > 0 ? accept4(s, NULL, NULL, SOCK_CLOEXEC) : -1;
		if (c >= 0)
			serve(c, uid), close(c);
		cpu_fast();
	}
	for (int i = 0; i < gov_n; i++)
		if (gov[i].was[0])
			rw(gov[i].path, NULL, 0, gov[i].was);
	if (!lstat(a.sun_path, &st) && st.st_ino == mine.st_ino) /* or the app was opened again and this is the new helper's */
		unlink(a.sun_path);
	return rc;
}
