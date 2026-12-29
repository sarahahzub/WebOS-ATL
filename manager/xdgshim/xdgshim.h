/*
 * xdgshim: a small Wayland proxy that gives xdg-shell clients (GTK 4 / ATL) a window on LG's webOS compositor (LSM),
 * which offers wl_shell + wl_webos_shell instead of xdg_wm_base.
 *
 *   xdgshim [listen-name|/abs/path]   (default: wayland-atl in $XDG_RUNTIME_DIR)
 *   xdgshim -1 /abs/path              single client: connect to the compositor FIRST from this process, then serve
 *       one client inline and exit when it disconnects. Used by the webOS wrapper app (exec'd by SAM) so the compositor
 *       sees the window as coming from the app's own pid; LSM only shows a launched app's window from that process.
 *   WAYLAND_DISPLAY=wayland-atl android-translation-layer app.apk
 *
 * Messages are forwarded byte for byte (fds included) except:
 *   - a fake "xdg_wm_base" v1 global is advertised next to wl_shell; binding it binds wl_shell at the same object id.
 *   - a fake "wl_data_device_manager" v3 global is advertised when the compositor offers none (webOS 4: GTK 4 binds
 *     wl_seat only once it has seen one, so without it an app has no input at all); the stub accepts sources and
 *     devices and never moves data, so clipboard / drag-and-drop stay off but keys and pointer work. Every swallowed
 *     message carrying a new object id (the fake bind, get_data_device, create_data_source) is gap-filled at once
 *     with a dummy wl_region on the client's wl_compositor: libwayland-server rejects gapped new ids
 *     (wl_map_reserve_new), so the swallowed id must exist server-side before the client's next new id arrives.
 *     wl_subcompositor is NOT faked: GTK only uses it for graphics offload and degrades without it, and a fake
 *     would have to emulate compositor-side subsurface composition, which the shim cannot do for EGL/dmabuf buffers.
 *   - xdg_wm_base.get_xdg_surface(S, surf) -> wl_shell.get_shell_surface(S, surf)
 *   - xdg_surface.get_toplevel(T)          -> wl_webos_shell.get_shell_surface(T, surf)
 *       + wl_shell_surface.set_toplevel + set_property appId/window type, and the shim sends the client
 *       xdg_toplevel.configure + xdg_surface.configure.
 *   - positioners/popups become dummy wl_regions (popups are not shown).
 *   - wl_shell_surface.ping is answered by the shim; webos close -> xdg_toplevel.close.
 * Objects the shim creates itself (wl_webos_shell, its buffers, regions, text_model) need ids the client won't use:
 * the shim keeps the ids of finished wl_display.sync / wl_surface.frame callbacks (it swallows their delete_id).
 *
 * Files:
 *   main.c       settings from the environment (struct config), listening socket, one process per client
 *   proxy.c      the message pump and the per-message rewrites (on_request / on_event), toplevels
 *   wire.c       sending messages: fd passing, the message builder, object type table
 *   cursor.c     the soft cursor drawn into the app's shm frames (one buffer pair per toplevel)
 *   pointer.c    D-pad mouse: remote arrows/OK -> a virtual pointer, CH+/CH- scroll, RED toggles
 *   video.c      hardware video: exported window element, the video hole and its colour key, imported elements
 *   textinput.c  zwp_text_input_v3 -> webOS text_model (the LG on-screen keyboard), phone typing and test keys FIFO
 *   protocol.h   opcode numbers of the Wayland interfaces used
 *
 * Env: XDGSHIM_APPID (default io.github.sarahahzub.webosatl.app), XDGSHIM_W/H (1920x1080), XDGSHIM_DEBUG=1, and per
 * feature (main.c).
 */
#ifndef XDGSHIM_H
#define XDGSHIM_H

#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "protocol.h"

/* evdev key codes (linux/input-event-codes.h) of the TV remote keys the shim handles */
enum {
	KEY_ESC = 1,
	KEY_BACKSPACE = 14,
	KEY_TAB = 15,
	KEY_ENTER = 28, /* remote OK arrives as KEY_ENTER */
	KEY_KPENTER = 96,
	KEY_HOME = 102,
	KEY_UP = 103,
	KEY_PAGEUP = 104,
	KEY_LEFT = 105,
	KEY_RIGHT = 106,
	KEY_END = 107,
	KEY_DOWN = 108,
	KEY_PAGEDOWN = 109,
	KEY_DELETE = 111,
	KEY_BACK = 158,
	KEY_NEXTSONG = 163,
	KEY_PREVIOUSSONG = 165,
	KEY_HOMEPAGE = 172,
	KEY_EXIT = 174,
	KEY_OK = 352,
	KEY_RED = 398,
	KEY_CHANNELUP = 402,
	KEY_CHANNELDOWN = 403,
	KEY_PREVIOUS = 412, /* the LG remote's BACK */
	KEY_MAX = 0x2ff,    /* above it: LG-private codes (1198/1199 with every Magic Remote pointer move) */
	BTN_LEFT = 0x110,
};

#define MAXID     65536       /* object ids tracked (client ids are small; server ids above 0xff000000 are not) */
#define FAKE_NAME 0xFFFF0A71u /* registry name of the fake xdg_wm_base global */
#define FAKE_TI   0xFFFF0A72u /* registry name of the fake zwp_text_input_manager_v3 global */
#define FAKE_DDM  0xFFFF0A73u /* registry name of the fake wl_data_device_manager global */
#define MAXSC     6           /* toplevels with a soft-cursor buffer pair */
#define CUR_W     24          /* soft cursor size in pixels */
#define CUR_H     34
#define KEY_PX    0xffff00ffu /* ATL paints the SurfaceView of a hardware video this colour (the video key) */

/* what an object id is: requests and events are only decoded for these */
enum {
	T_NONE,
	T_REG,      /* wl_registry */
	T_CB,       /* wl_callback (sync, frame): its id is harvested when it is deleted */
	T_COMP,     /* wl_compositor */
	T_XWM,      /* fake xdg_wm_base = real wl_shell */
	T_XSURF,    /* xdg_surface = wl_shell_surface */
	T_XTOP,     /* xdg_toplevel = wl_webos_shell_surface */
	T_XPOS,     /* xdg_positioner = dummy wl_region */
	T_XPOP,     /* xdg_popup = dummy wl_region */
	T_SEAT,     /* wl_seat */
	T_PTR,      /* wl_pointer */
	T_SURF,     /* wl_surface */
	T_SUBC,     /* wl_subcompositor */
	T_KBD,      /* wl_keyboard */
	T_SHM,      /* wl_shm */
	T_POOL,     /* the client's wl_shm_pool */
	T_BUF,      /* the client's wl_buffer */
	T_BACK,     /* an object of the shim's own (buffer, region): its delete_id gives the id back */
	T_FOREIGN,  /* wl_webos_foreign */
	T_EXPORTED, /* wl_webos_exported */
	T_IMPORTED, /* wl_webos_imported */
	T_GROUP,    /* wl_webos_surface_group_compositor / _group / _layer (group.c) */
	T_TIM,      /* fake zwp_text_input_manager_v3 = real text_model_factory */
	T_TI,       /* zwp_text_input_v3 = text_model (same id) */
	T_TM,       /* a text_model of the shim's own */
	T_DDM,      /* fake wl_data_device_manager (stub: no server object behind it) */
	T_DDEV,     /* a wl_data_device of the stub manager */
	T_DRM,      /* wl_drm (EGL buffers): create_prime_buffer carries a dma-buf fd */
	T_DMABUF,   /* zwp_linux_dmabuf_v1 */
	T_DMAPAR,   /* zwp_linux_buffer_params_v1: add carries a dma-buf fd */
	T_DMAFB,    /* zwp_linux_dmabuf_feedback_v1 (v4): format_table carries an fd */
	T_MALI,     /* mali_buffer_sharing (ARM's Mali EGL): create_buffer carries the buffer's dma-buf fd */
	T_DSRC      /* a wl_data_source of the stub manager */
};

/* one end of the proxy: a socket, bytes read but not yet handled, and the fds that came with them */
struct side {
	int fd;
	uint8_t buf[1 << 16];
	size_t len;
	int fds[64];
	int nfds;
};
extern struct side cli, srv; /* cli: the app (ATL), srv: the compositor */

/* a message the shim writes itself: mb_start(), mb_u() / mb_s() / mb_a() for each argument, mb_send() */
struct mb {
	uint32_t w[512];
	int n;
};

#define D(...)                                                                                                         \
	do {                                                                                                           \
		if (cfg.debug) fprintf(stderr, "xdgshim: " __VA_ARGS__);                                               \
	} while (0)

/* settings, read once from the environment in main() */
struct config {
	int debug;               /* XDGSHIM_DEBUG */
	const char *appid;       /* XDGSHIM_APPID: the webOS app id the windows belong to */
	int w, h;                /* XDGSHIM_W / XDGSHIM_H: window size (1920x1080) */
	int no_ddm;              /* XDGSHIM_NODDM=1: never fake wl_data_device_manager */
	int no_subsurf;          /* XDGSHIM_SUBSURF=0: subsurfaces never get a buffer (TV browser: LSM showed Chromium's
	                            bubbles, e.g. the fullscreen exit hint, as appId-less cards that minimized the app) */
	int no_opaque;           /* XDGSHIM_NOOPAQUE=1: drop set_opaque_region (video below a transparent window) */
	int alpha_debug;         /* XDGSHIM_ALPHA=1: log frame pixels */
	int clear_all;           /* XDGSHIM_CLEAR=1 (video tests): the whole window transparent */
	int soft_cursor;         /* XDGSHIM_SOFTCURSOR=0: no soft cursor (and no video hole) */
	int hover;               /* XDGSHIM_HOVER=0: the app only sees the pointer during a click */
	int text_input;          /* XDGSHIM_TEXTINPUT=0: no on-screen keyboard bridge */
	const char *relay;       /* XDGSHIM_RELAY: FIFO for webOS cursor moves (atld forwards them) */
	const char *group_name;  /* XDGSHIM_GROUP: own a webOS surface group of this name (group.c) */
	const char *shown_path;  /* XDGSHIM_SHOWN: file written when the toplevel is first on screen (group.c) */
	const char *hold_path;   /* XDGSHIM_HOLD: file there while a web page of the app is in front (proxy.c) */
	const char *export_path; /* XDGSHIM_EXPORT: export the toplevel as a video element, window id -> this file */
	uint32_t export_type;    /* XDGSHIM_EXPORT_TYPE */
	int no_unmute;           /* XDGSHIM_NOUNMUTE=1: never set the exported element's "mute" to "off" */
	int no_hole;             /* XDGSHIM_NOHOLE=1: no video hole */
	int hole_rectmode;       /* XDGSHIM_HOLE=rect: the whole video rect transparent */
	int hole_clear;          /* XDGSHIM_HOLE=clear: GTK punched the real hole; pass pixels through */
	int dim_floor;           /* XDGSHIM_DIM: alpha of dark pixels behind an overlay over the video (0 = off) */
	const char *import_path; /* XDGSHIM_IMPORT: a video element window id to import (punch-through) */
	double home_close; /* XDGSHIM_HOME_CLOSE: seconds a minimized window waits before the app is closed (3; 0 =
	                      never) */
};
extern struct config cfg;

/* the app's wl_shm pools and buffers (the soft cursor copies frames out of them) */
struct shm_pool {
	int fd;
	uint8_t *map;
	size_t size;
};
struct shm_buf {
	uint32_t pool, off, w, h, stride, fmt;
};

/* the proxy: object table, globals of the compositor, spare ids, the client's fds */
struct proxy_state {
	uint8_t type[MAXID];         /* T_* of each object id */
	uint32_t surf_of[MAXID];     /* xdg_surface/toplevel id -> wl_surface id */
	uint32_t xsurf_of[MAXID];    /* toplevel id -> xdg_surface id */
	uint32_t last_buf[MAXID];    /* last buffer a blocked surface tried to attach */
	uint8_t dbg_att[MAXID];      /* XDGSHIM_DEBUG: first buffer on a non-main surface logged */
	uint8_t allowed_surf[MAXID]; /* surfaces that may show content: toplevels and their subsurfaces */
	uint8_t hidden_surf[MAXID];  /* wl_surface ids of popups: never attach a buffer, so LSM never maps them */
	uint8_t surf_new[MAXID];     /* what came for the surface since its last commit: a buffer, damage */
	uint32_t shell_name, webos_name, webos_ver;          /* registry names / version of the compositor's globals */
	uint32_t comp_id, reg_id, webos_id, subc_id, shm_id; /* object ids of wl_compositor, wl_registry... */
	uint32_t ddm_ver;                                    /* version of the compositor's wl_data_device_manager */
	int ddm_seen, subc_seen;       /* the compositor offers wl_data_device_manager / wl_subcompositor */
	int ddm_faked, globals_logged; /* the stub manager is advertised; the globals summary is logged */
	uint32_t serial;               /* next xdg_surface.configure serial */
	uint32_t synth_serial;         /* serials of input events the shim makes up */
	uint32_t main_surf;            /* wl_surface id of the active toplevel */
	uint32_t spare[16];            /* spare object ids harvested from finished callbacks */
	int nspare;
	int cfdq[64], ncfdq; /* dups of the client's fds, in arrival order: create_pool takes the next one for its
	                        mmap, and pump() closes only the consumed prefix — an fd that arrives before its
	                        message stays queued until that message is parsed */
	int fd_used;         /* index of the next unconsumed fd in cfdq */
	struct side fdcarrier;
	struct shm_pool spool[MAXID];
	struct shm_buf sbuf[MAXID];
};
extern struct proxy_state wl;

/* close on Home (home_check) */
struct home_state {
	double since, closed_at;
	uint32_t obj;
	int raised; /* asked for its place in front again (XDGSHIM_HOLD) since it was hidden */
};
extern struct home_state home;

/* the soft cursor: per toplevel two shim-owned buffers the frames are copied into */
struct backbuf {
	uint32_t id;
	uint8_t *map;
	int busy;
	int cx, cy, cvalid;
	uint32_t save[CUR_W * CUR_H];
};
struct scs { /* one per toplevel */
	int used;
	unsigned seq;
	uint32_t surf;    /* wl_surface id */
	int mode;         /* 0 unknown, 1 shm composited, 2 pass-through */
	uint32_t pending; /* app buffer attached since the last commit */
	struct backbuf back[2];
	uint8_t *base;
	size_t total; /* memfd mapping holding both buffers */
	uint32_t pool_id;
	int ready, w, h, stride, latest;
	uint32_t
	    shown; /* app buffer attached by pass-through (0: none), the frame to copy when copies are needed again */
};
struct cursor_state {
	struct scs top[MAXSC];
	struct scs *act; /* topmost live toplevel: gets the pointer focus and shows the arrow */
	unsigned seq;
	int visible;    /* arrow shown (after the first D-pad input) */
	int dirty;      /* arrow moved but the target buffer was busy */
	int in_present; /* sc_present() is running (it pumps compositor events while it waits for a buffer) */
};
extern struct cursor_state sc;

/* the D-pad pointer */
struct pointer_state {
	int mouse;         /* arrows move the pointer (XDGSHIM_DPAD=mouse, default) or pass as keys; RED toggles */
	uint32_t obj, in;  /* the client's wl_pointer, and whether it has entered the active toplevel */
	uint32_t x, y;     /* position (wl_fixed) */
	double last_dpad;  /* last D-pad pointer input: briefly filter echoes of synthetic motion */
	double last_click; /* text input opens the keyboard only right after a click */
	double last_ok;    /* ... or right after the remote's OK in focus mode (keys reach the app, no click) */
	int click_x, click_y;
	int held[4]; /* up down left right */
	double held_since[4], last_tick;
	int ok_down;
	double ok_down_at, ok_release_at; /* OK held at least MIN_TAP: some toolkits drop 1-3 ms taps */
	int ni_fd;                        /* /tmp/netinput.pointer.sock (webOS cursor moves for EGL apps) */
	int relay_fd;                     /* XDGSHIM_RELAY FIFO */
};
extern struct pointer_state ptr;

/* hardware video */
struct video_state {
	uint32_t foreign_name, foreign_ver; /* the compositor's wl_webos_foreign global */
	uint32_t foreign_id;                /* our wl_webos_foreign for imports */
	uint32_t exported_id, exported_ver; /* the exported element of the toplevel */
	uint32_t export_surf;               /* the wl_surface that was exported */
	int hole_on, hole_rect[4];          /* video plane rect (1920x1080 coordinates) while a video plays */
	double key_grace_until;             /* after the hole closed: leftover key pixels are drawn black until then */
	uint32_t imported_id;
	char imported_wid[128];
};
extern struct video_state vid;

/* webOS surface group owned by the toplevel (group.c) */
struct group_state {
	uint32_t comp_name;                   /* the compositor's wl_webos_surface_group_compositor global */
	uint32_t comp_id, group_id, layer_id; /* our objects */
};
extern struct group_state grp;
void group_shown(uint32_t surface);

/* the on-screen keyboard bridge (zwp_text_input_v3 <-> text_model) */
struct ime_state {
	uint32_t tmf_name, tmf_obj; /* compositor's text_model_factory global and object (= manager id) */
	uint32_t tm_id, tm_serial;  /* current text_model */
	int tm_active, tm_shown;
	double tm_closed_at;                /* BACK that closed the keyboard is not passed on */
	double tm_idle_at;                  /* panel hidden by the compositor (BACK): deactivate then */
	double enter_at, enter_hide_at;     /* the keyboard's Enter: when, and when it closes the keyboard */
	int enter_keep;                     /* the app asked for the keyboard again after that Enter (a new line) */
	uint32_t ti_id, ti_seat, ti_serial; /* client: newest zwp_text_input_v3, its seat, commits so far */
	int ti_entered, ti_on, ti_pend_on, ti_dirty;
	char ti_text[4100];
	uint32_t ti_cursor, ti_hint, ti_purpose;
	int ti_rect[4];               /* caret rectangle (surface coordinates) */
	uint32_t kbd_focus, kbd_surf; /* client wl_keyboard holding the focus, and its surface */
	int kbd_swallowed;            /* keyboard leave hidden from the client while the VKB is up */
	char ti_prefix[400];          /* phone typing files: <prefix>.in, <prefix>.state */
	int ti_fifo;
};
extern struct ime_state ime;

/* functions shared between the files */
/* wire.c */
__attribute__((noreturn)) void die(const char *m);
void out(struct side *to, const int *fds, int nfds, const void *p, size_t n);
int msg_nfds(uint32_t obj, uint32_t op, int is_client);
void mb_start(struct mb *m, uint32_t obj, uint16_t op);
void mb_u(struct mb *m, uint32_t v);
void mb_s(struct mb *m, const char *s);
void mb_a(struct mb *m, const uint32_t *a, int cnt);
void mb_send(struct mb *m, struct side *to);
const char *str_arg(const uint32_t *a, uint32_t *words);
void settype(uint32_t id, int t);
int gettype(uint32_t id);
double now_s(void);
uint32_t now_ms(void);
void dummy_region(uint32_t id);
/* cursor.c */
struct scs *sc_find(uint32_t surf);
void sc_commit(struct scs *s);
void sc_refresh(struct scs *s);
void sc_cursor_refresh(void);
void sc_wake(struct scs *s);
void sc_activate(struct scs *s);
struct scs *sc_add(uint32_t surf);
void sc_remove(uint32_t surf);
/* pointer.c */
void dpad_reset(void);
void dpad_fallback(const char *cmd);
uint32_t remote_code(uint32_t key);
int dpad_active(void);
void dpad_tick(void);
int dpad_key(uint32_t key, uint32_t state);
/* video.c */
void video_frame(struct scs *s, uint8_t *dst, size_t sz);
void try_export(void);
void try_group(void);
void group_event(uint32_t obj, uint16_t op);
void try_region(void);
void try_import(void);
/* textinput.c */
void ti_state(void);
void tm_idle_check(void);
void ti_click(void);
void ti_ok(void);
void ti_enter(void);
void tm_event(uint32_t op, const uint32_t *a);
void ti_fifo_read(void);
void ti_open(void);
void ti_request(int t, uint32_t obj, uint32_t op, const uint32_t *a);
/* proxy.c */
int pump(struct side *from, struct side *to, int is_client);
void connect_srv(const char *target);
void home_check(void);
void serve(int cfd, const char *target);

#endif
