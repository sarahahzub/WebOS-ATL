/* An event queue destroyed while proxies are still attached to it.
 *
 * Some GPU drivers (ARM Mali r17p0 on webOS 8) destroy their private Wayland event queue while proxies they made on it
 * (wl_callback, mali_buffer_sharing) are still alive, and later create new objects from those proxies. With
 * libwayland-client up to 1.21 the proxies kept pointing at the freed queue, which the driver never used again. Since
 * 1.22 the queue unlinks them and sets their queue to NULL ("queue ... destroyed while proxies still attached"), and
 * the next object created from one of them dereferences that NULL queue: SIGSEGV at address 0xc in wl_list_insert,
 * on the driver's first draw (glClear). ATL bundles libwayland-client 1.23, so these TVs failed the GPU check and drew
 * on the CPU.
 *
 * This wl_event_queue_destroy runs first (the library is the executable's first dependency): it moves the proxies
 * still on the queue to the display's default queue and drops their listeners, then calls libwayland's. Objects made
 * from them later get a valid queue (the default one, or the one the driver sets); events still sent to the old
 * proxies are discarded when the default queue is dispatched, as they were never dispatched before.
 *
 * The struct layouts are those of libwayland-client 1.22-1.24 (wayland-client.c); every proxy is checked against the
 * queue before it is touched, and nothing is changed when they do not match. */
#include <dlfcn.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <wayland-client.h>

struct atl_wl_proxy {
	struct {
		const struct wl_interface *interface;
		const void *implementation;
		uint32_t id;
	} object;
	struct wl_display *display;
	struct wl_event_queue *queue;
	uint32_t flags;
	int refcount;
	void *user_data;
	void *dispatcher;
	uint32_t version;
	const char *const *tag;
	struct wl_list queue_link;
};

struct atl_wl_event_queue {
	struct wl_list event_list;
	struct wl_list proxy_list;
	struct wl_display *display;
	char *name;
};

__attribute__((visibility("default"))) void wl_event_queue_destroy(struct wl_event_queue *queue)
{
	static void (*real_destroy)(struct wl_event_queue *);
	static int logged;
	if (!real_destroy)
		real_destroy = (void (*)(struct wl_event_queue *))dlsym(RTLD_NEXT, "wl_event_queue_destroy");
	struct atl_wl_event_queue *q = (struct atl_wl_event_queue *)queue;
	int moved = 0;
	while (q && q->proxy_list.next && q->proxy_list.next != &q->proxy_list && moved < 100000) {
		struct atl_wl_proxy *proxy = (struct atl_wl_proxy *)((char *)q->proxy_list.next - offsetof(struct atl_wl_proxy, queue_link));
		if (proxy->queue != queue || proxy->display != q->display)
			break; /* not the layout we know: leave it to libwayland */
		proxy->object.implementation = NULL;
		proxy->dispatcher = NULL;
		wl_proxy_set_queue((struct wl_proxy *)proxy, NULL);
		moved++;
	}
	if (moved && logged < 5) {
		logged++;
		fprintf(stderr, "ATL: an event queue was destroyed with %d proxies still attached; they were moved to the default queue\n", moved);
	}
	if (real_destroy)
		real_destroy(queue);
}
