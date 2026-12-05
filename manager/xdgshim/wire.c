/* wire.c: writing Wayland messages. out() sends bytes plus exactly the fds passed for that message;
 * msg_nfds() says, from the message signature, how many fds a message carries, so an fd never rides
 * with an earlier message in the same chunk; the message builder (struct mb) writes the shim's own
 * messages; the object type table says what each id is. */

#include "xdgshim.h"

void die(const char *m)
{
	perror(m);
	exit(1);
}

/* --- output with fds for this message only --- */
void out(struct side *to, const int *fds, int nfds, const void *p, size_t n)
{
	struct iovec iov = {(void *)p, n};
	struct msghdr mh = {.msg_iov = &iov, .msg_iovlen = 1};
	char cbuf[CMSG_SPACE(sizeof(int) * 64)];
	if (fds && nfds) {
		mh.msg_control = cbuf;
		mh.msg_controllen = CMSG_SPACE(sizeof(int) * nfds);
		struct cmsghdr *c = CMSG_FIRSTHDR(&mh); /* never NULL: msg_controllen covers one header */
		if (!c) die("cmsg");
		c->cmsg_level = SOL_SOCKET;
		c->cmsg_type = SCM_RIGHTS;
		c->cmsg_len = CMSG_LEN(sizeof(int) * nfds);
		memcpy(CMSG_DATA(c), fds, sizeof(int) * nfds);
	}
	while (n) {
		ssize_t r = sendmsg(to->fd, &mh, MSG_NOSIGNAL);
		if (r < 0) {
			if (errno == EINTR) continue;
			fprintf(stderr, "xdgshim: send to %s failed: %s\n", to == &srv ? "compositor" : "client",
			        strerror(errno));
			exit(0);
		}
		if (fds && nfds) {
			for (int i = 0; i < nfds; i++) close(fds[i]);
			mh.msg_control = NULL;
			mh.msg_controllen = 0;
		}
		n -= r;
		iov.iov_base = (char *)iov.iov_base + r;
		iov.iov_len = n;
	}
}

/* How many fds a message carries, from the object type + opcode (the Wayland signature of the message).
 * Only two fd-carrying messages reach this shim in practice — wl_shm.create_pool (client -> server) and
 * wl_keyboard.keymap (server -> client) — but the rule is general: every fd rides with the message whose
 * signature declares it, never with an earlier message in the same chunk, and an fd that arrives before
 * its message stays queued in its side's fds until that message is parsed. Anything the table does not
 * know (an interface the shim does not track) declares 0: its fds stay queued rather than being handed
 * to the wrong message, and pump() names them in the debug log. */
int msg_nfds(uint32_t obj, uint32_t op, int is_client)
{
	int t = gettype(obj);
	if (is_client && t == T_SHM && op == WL_SHM_CREATE_POOL) return 1;
	if (!is_client && t == T_KBD && op == WL_KEYBOARD_KEYMAP) return 1;
	/* EGL (GSK GPU renderer, ATL_GL=lg): LG's libEGL sends its buffers as dma-buf fds. Without these the fd never
	 * reached the compositor ("invalid arguments for wl_drm.create_prime_buffer") and GTK quit. */
	if (is_client && t == T_DRM && op == 3) return 1;    /* wl_drm.create_prime_buffer(id, fd, ...) */
	if (is_client && t == T_DMAPAR && op == 1) return 1; /* zwp_linux_buffer_params_v1.add(fd, ...) */
	if (!is_client && t == T_DMAFB && op == 1) return 1; /* zwp_linux_dmabuf_feedback_v1.format_table(fd, size) */
	/* mali_buffer_sharing.create_buffer(new_id wl_buffer, int w, int h, uint stride, uint format, uint, uint, fd):
	   signature niiuuuuh in ARM's libmali (v5); without its fd LG's compositor ended the client ("invalid arguments
	   for mali_buffer_sharing.create_buffer": no GPU drawing on Mali TVs such as a 2025 QNED, Mali-G57) */
	if (is_client && t == T_MALI && op == 0) return 1;
	return 0;
}

void mb_start(struct mb *m, uint32_t obj, uint16_t op)
{
	m->w[0] = obj;
	m->w[1] = op;
	m->n = 2;
}

void mb_u(struct mb *m, uint32_t v)
{
	m->w[m->n++] = v;
}

void mb_s(struct mb *m, const char *s)
{
	uint32_t l = strlen(s) + 1;
	mb_u(m, l);
	memset(&m->w[m->n], 0, (l + 3) & ~3u);
	memcpy(&m->w[m->n], s, l);
	m->n += (l + 3) / 4;
}

void mb_a(struct mb *m, const uint32_t *a, int cnt)
{
	mb_u(m, cnt * 4);
	for (int i = 0; i < cnt; i++) mb_u(m, a[i]);
}

void mb_send(struct mb *m, struct side *to)
{
	m->w[1] |= (uint32_t)(m->n * 4) << 16;
	out(to, NULL, 0, m->w, m->n * 4);
}

const char *str_arg(const uint32_t *a, uint32_t *words)
{
	*words = 1 + (a[0] + 3) / 4;
	return a[0] ? (const char *)(a + 1) : "";
}

void settype(uint32_t id, int t)
{
	if (id < MAXID) wl.type[id] = t;
}

int gettype(uint32_t id)
{
	return id < MAXID ? wl.type[id] : T_NONE;
}

double now_s(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

uint32_t now_ms(void)
{
	return (uint32_t)(now_s() * 1000);
}

void dummy_region(uint32_t id)
{
	struct mb m;
	if (!wl.comp_id) {
		fprintf(stderr, "xdgshim: no wl_compositor yet for dummy %u\n", id);
		return;
	}
	mb_start(&m, wl.comp_id, WL_COMPOSITOR_CREATE_REGION);
	mb_u(&m, id);
	mb_send(&m, &srv);
}
