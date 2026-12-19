/* textinput.c: GTK's zwp_text_input_v3 -> webOS text_model (the LG on-screen keyboard).
 * The compositor has no zwp_text_input_manager_v3, so GTK never asks for a keyboard. The shim advertises a fake one
 * (v1) next to text_model_factory. Binding it binds text_model_factory at the same id and get_text_input(id) becomes
 * create_text_model(id): the server must see every client id in order (a gap is "invalid arguments"), so the
 * text_input and our text_model share one id. text_model has no destructor, so a destroyed text_input's id is never
 * given back (no delete_id). Requests are translated (protocol.h):
 *   enable+commit right after a click -> text_model.activate + show_input_panel (focus without a click, e.g. a
 *   dialog's first field, only marks the field focused), disable+commit -> hide_input_panel + deactivate; in focus
 *   mode the remote's OK counts as the click (it reaches the app as a key), and OK on a focused field reopens it;
 *   text_model commit_string / preedit_string / delete_surrounding_text -> the same text_input events + done;
 *   keysym: printable -> commit_string, BackSpace/Return/arrows/... -> wl_keyboard keys (Return also hides).
 * Phone typing (main client only): <prefix>.state is rewritten on every change (focused, shown, purpose, cursor, text
 * as hex); <prefix>.in is a FIFO of "<replace 0|1> <enter 0|1> <hex utf-8>" lines that go into the focused field; a
 * line "k <evdev code> <1 down|0 up>" is a remote key (tests: no LG input, the screen stays off).
 * prefix = XDGSHIM_TI, default <dir of XDGSHIM_RELAY>/ti. XDGSHIM_TEXTINPUT=0: all off. */

#include "xdgshim.h"

struct ime_state ime = {.ti_pend_on = -1, .ti_fifo = -1};

static void ti_done(void);
static void ti_commit_str(const char *s);
static void ti_key(uint32_t key, uint32_t state) /* synthetic wl_keyboard.key to the focused keyboard */;
static void tm_hide(void);
static void tm_show(void);
static void ti_apply(void) /* client text_input.commit */;
static int utf8_put(char *o, uint32_t u);

void ti_state(void)
{
	char p[420], tmp[430];
	if (!ime.ti_prefix[0]) return;
	snprintf(p, sizeof p, "%s.state", ime.ti_prefix);
	snprintf(tmp, sizeof tmp, "%s.tmp", p);
	FILE *f = fopen(tmp, "w");
	if (!f) return;
	fprintf(f, "focused=%d\nshown=%d\npurpose=%u\nhint=%u\ncursor=%u\npid=%d\ntext=", ime.ti_on && ime.ti_id,
	        ime.tm_shown, ime.ti_purpose, ime.ti_hint, ime.ti_cursor, (int)getpid());
	for (const unsigned char *c = (const unsigned char *)ime.ti_text; *c; c++) fprintf(f, "%02x", *c);
	fputs("\n", f);
	fclose(f);
	chmod(tmp, 0666);
	rename(tmp, p);
}

static void ti_done(void)
{
	struct mb b;
	mb_start(&b, ime.ti_id, ZWP_TEXT_INPUT_V3_DONE);
	mb_u(&b, ime.ti_serial);
	mb_send(&b, &cli);
}

static void ti_commit_str(const char *s)
{
	struct mb b;
	mb_start(&b, ime.ti_id, ZWP_TEXT_INPUT_V3_COMMIT_STRING);
	mb_s(&b, s);
	mb_send(&b, &cli);
}

static void ti_key(uint32_t key, uint32_t state) /* synthetic wl_keyboard.key to the focused keyboard */
{
	struct mb b;
	if (!ime.kbd_focus) return;
	mb_start(&b, ime.kbd_focus, WL_KEYBOARD_KEY);
	mb_u(&b, wl.synth_serial++);
	mb_u(&b, now_ms());
	mb_u(&b, key);
	mb_u(&b, state);
	mb_send(&b, &cli);
}

static void tm_hide(void)
{
	struct mb b;
	if (!ime.tm_id || !ime.tm_active) return;
	mb_start(&b, ime.tm_id, TEXT_MODEL_HIDE_INPUT_PANEL);
	mb_send(&b, &srv);
	mb_start(&b, ime.tm_id, TEXT_MODEL_DEACTIVATE);
	mb_u(&b, ime.ti_seat);
	mb_send(&b, &srv);
	ime.tm_active = ime.tm_shown = 0;
	ime.tm_id = 0; /* the compositor destroys a text_model after deactivate ("invalid object" on reuse) */
	D("text: keyboard hidden\n");
}

static void tm_show(void)
{
	struct mb b;
	uint32_t surf = ime.kbd_surf ? ime.kbd_surf : wl.main_surf;
	if (!ime.tm_id && ime.tmf_obj && wl.nspare > 0) { /* a fresh text_model for every activation */
		ime.tm_id = wl.spare[--wl.nspare];
		settype(ime.tm_id, T_TM);
		ime.tm_active = 0;
		mb_start(&b, ime.tmf_obj, TEXT_MODEL_FACTORY_CREATE_TEXT_MODEL);
		mb_u(&b, ime.tm_id);
		mb_send(&b, &srv);
	}
	if (!ime.tm_id || !ime.ti_seat || !surf) {
		D("text: no text_model (seat %u, surf %u)\n", ime.ti_seat, surf);
		return;
	}
	mb_start(&b, ime.tm_id, TEXT_MODEL_SET_CONTENT_TYPE);
	mb_u(&b, ime.ti_hint);
	mb_u(&b, ime.ti_purpose > 8 ? (ime.ti_purpose == 9 ? 2 : ime.ti_purpose - 1) : ime.ti_purpose);
	mb_send(&b, &srv);
	if (!ime.tm_active) {
		mb_start(&b, ime.tm_id, TEXT_MODEL_ACTIVATE);
		mb_u(&b, ++ime.tm_serial);
		mb_u(&b, ime.ti_seat);
		mb_u(&b, surf);
		mb_send(&b, &srv);
	}
	mb_start(&b, ime.tm_id, TEXT_MODEL_COMMIT);
	mb_send(&b, &srv);
	mb_start(&b, ime.tm_id, TEXT_MODEL_SHOW_INPUT_PANEL);
	mb_send(&b, &srv);
	ime.tm_active = ime.tm_shown = 1;
	ime.tm_idle_at = 0;
	D("text: keyboard shown (seat %u, wl_surface %u, purpose %u)\n", ime.ti_seat, surf, ime.ti_purpose);
}

/* the compositor hid the panel itself (BACK on the keyboard) but the text_model stays active and keeps the remote's
   keys (arrows/OK went to the hidden keyboard, OK reopened it): deactivate unless it came back within 0.4 s */
void tm_idle_check(void)
{
	if (ime.enter_hide_at && now_s() >= ime.enter_hide_at) {
		ime.enter_hide_at = 0;
		if (!ime.enter_keep && ime.tm_shown) {
			D("text: Enter: keyboard closed\n");
			tm_hide();
			ti_state();
		}
	}
	if (!ime.tm_idle_at || now_s() < ime.tm_idle_at) return;
	ime.tm_idle_at = 0;
	if (ime.tm_active && !ime.tm_shown) {
		D("text: panel closed by the compositor, deactivating\n");
		tm_hide();
		ti_state();
	}
}

/* A show request can reach the FIFO before GTK commits its enable on
 * the Wayland socket. Consume it once, only for a live input connection. */
static double show_until;

static void ti_apply(void) /* client text_input.commit */
{
	if (ime.ti_pend_on >= 0)
		D("text: %s (%.1f s after a click at y %d, caret y %d h %d)\n", ime.ti_pend_on ? "enable" : "disable",
		  now_s() - ptr.last_click, ptr.click_y, ime.ti_rect[1], ime.ti_rect[3]);
	if (ime.ti_pend_on == 1) {
		ime.ti_on = 1;
		/* clicked on the field: open the keyboard (a click that only opened a dialog whose field takes the
		   focus is elsewhere: the caret is more than 80 px above/below the click) */
		int cy = ime.ti_rect[1] + ime.ti_rect[3] / 2;
		if (ime.enter_at && now_s() - ime.enter_at < 1.0) {
			/* the app wants the keyboard again right after its Enter (ATL: a new line in a multi-line
			   field, or the next field): it stays open */
			D("text: Enter: the app keeps the keyboard\n");
			ime.enter_keep = 1;
			ime.enter_hide_at = 0;
			if (!ime.tm_shown) tm_show();
		} else if ((now_s() < show_until && !ime.tm_shown) ||
		           (now_s() - ptr.last_click < 1.5 && (!ime.ti_rect[3] || abs(cy - ptr.click_y) < 80)) ||
		           now_s() - ptr.last_ok < 1.5)
			tm_show();
		show_until = 0;
	} else if (ime.ti_pend_on == 0) {
		show_until = 0;
		ime.ti_on = 0;
		tm_hide();
	}
	ime.ti_pend_on = -1;
	ti_state();
	ime.ti_dirty = 0;
}

/* a click on the already focused field (GTK asks for the keyboard again only for touch) */
void ti_click(void)
{
	if (!ime.ti_id || !ime.ti_on || ime.tm_shown || !ime.ti_rect[3]) return;
	if (abs(ime.ti_rect[1] + ime.ti_rect[3] / 2 - ptr.click_y) < 40 && ptr.click_x > ime.ti_rect[0] - 200 &&
	    ptr.click_x < ime.ti_rect[0] + 1200) {
		D("text: click on the focused field\n");
		tm_show();
		ti_state();
	}
}

/* focus mode: the remote's OK, before it goes to the app. A field that takes the focus from it (enable within
   1.5 s) gets the keyboard in ti_apply; OK on the already focused field opens it again (it was closed with BACK or
   Enter). Apps that draw their own text fields (Flutter) report no caret, so ti_click cannot match them. */
void ti_ok(void)
{
	ptr.last_ok = now_s();
	if (ime.ti_id && ime.ti_on && !ime.tm_shown && now_s() - ime.tm_closed_at > 0.8) {
		D("text: OK on the focused field\n");
		tm_show();
		ti_state();
	}
}

void ti_enter(void)
{
	struct mb b;
	if (!ime.ti_id || ime.ti_entered || !ime.kbd_surf) return;
	mb_start(&b, ime.ti_id, ZWP_TEXT_INPUT_V3_ENTER);
	mb_u(&b, ime.kbd_surf);
	mb_send(&b, &cli);
	ime.ti_entered = 1;
}

static int utf8_put(char *o, uint32_t u)
{
	if (u < 0x80) {
		o[0] = u;
		return 1;
	}
	if (u < 0x800) {
		o[0] = 0xc0 | u >> 6;
		o[1] = 0x80 | (u & 63);
		return 2;
	}
	if (u < 0x10000) {
		o[0] = 0xe0 | u >> 12;
		o[1] = 0x80 | (u >> 6 & 63);
		o[2] = 0x80 | (u & 63);
		return 3;
	}
	o[0] = 0xf0 | u >> 18;
	o[1] = 0x80 | (u >> 12 & 63);
	o[2] = 0x80 | (u >> 6 & 63);
	o[3] = 0x80 | (u & 63);
	return 4;
}

/* a key of LG's on-screen keyboard (text_model keysym; "s SYM STATE" on the test fifo goes the same way) */
static void tm_keysym(uint32_t sym, uint32_t st)
{
	uint32_t key = 0;
	D("text: keysym 0x%x state %u\n", sym, st);
	switch (sym) {
	case 0xff08:
		key = KEY_BACKSPACE;
		break; /* XKB keysyms */
	case 0xff0d:
	case 0xff8d:
		/* KEY_KPENTER, not KEY_ENTER: the remote's OK is KEY_ENTER on some models, and ATL gives the
		   keyboard's Enter to the text field (a new line, or the field's action) */
		key = KEY_KPENTER;
		break;
	case 0xff09:
		key = KEY_TAB;
		break;
	case 0xff1b:
		key = KEY_ESC;
		break;
	case 0xffff:
		key = KEY_DELETE;
		break;
	case 0xff50:
		key = KEY_HOME;
		break;
	case 0xff57:
		key = KEY_END;
		break;
	case 0xff51:
	case 0xff52:
	case 0xff53:
	case 0xff54:
		return; /* arrows: the remote left the keyboard's edge */
	}
	if (key) {
		if (key == KEY_KPENTER && st) {
			ime.enter_at = now_s();
			ime.enter_keep = 0;
		}
		ti_key(key, st);
		/* the keyboard closes after Enter, 0.3 s later: a multi-line field asks for it again first */
		if (key == KEY_KPENTER && !st && !ime.enter_keep) ime.enter_hide_at = now_s() + 0.3;
		return;
	}
	uint32_t u = (sym >= 0x20 && sym <= 0xff) ? sym : (sym & 0xff000000) == 0x01000000 ? sym & 0xffffff : 0;
	/* LG's keyboard also sends keysyms of its own in 0x012xxxxx (0x1200201, 0x1200202 seen): they are no
	   Unicode code points, and committed as text they became 4 bytes of invalid UTF-8 ("����" in the field) */
	if (u > 0x10ffff || (u >= 0xd800 && u <= 0xdfff)) {
		D("text: keysym 0x%x is no character: ignored\n", sym);
		return;
	}
	if (u && st) {
		char s[8] = {0};
		utf8_put(s, u);
		ti_commit_str(s);
		ti_done();
	}
}

/* text_model events (keyboard -> app) */
void tm_event(uint32_t op, const uint32_t *a)
{
	struct mb b;
	uint32_t w;
	if (!ime.ti_id) return;
	if (op == TEXT_MODEL_COMMIT_STRING) { /* (serial, text) */
		const char *s = str_arg(a + 1, &w);
		D("text: commit_string '%s'\n", s);
		if (!strcmp(s, "\n") || !strcmp(s, "\r")) { /* the keyboard's Enter as text: as its Enter key */
			tm_keysym(0xff0d, 1);
			tm_keysym(0xff0d, 0);
			return;
		}
		ti_commit_str(s);
		ti_done();
	} else if (op == TEXT_MODEL_PREEDIT_STRING) { /* (serial, text, commit) */
		const char *s = str_arg(a + 1, &w);
		mb_start(&b, ime.ti_id, ZWP_TEXT_INPUT_V3_PREEDIT_STRING);
		mb_s(&b, s);
		mb_u(&b, strlen(s));
		mb_u(&b, strlen(s));
		mb_send(&b, &cli);
		ti_done();
	} else if (op == TEXT_MODEL_DELETE_SURROUNDING_TEXT) { /* (serial, index, length) */
		int32_t idx = (int32_t)a[1];
		uint32_t len = a[2];
		uint32_t before = idx < 0 ? (uint32_t)-idx : 0, after = len > before ? len - before : 0;
		/* LG's keyboard sends length 0xffffffff (-1) for "to the end of the text": as bytes after the cursor
		   GTK counted 4 GB of text past its buffer. Use the bytes after the cursor of the text the app
		   reported. */
		if (len > INT32_MAX) {
			size_t tl = strlen(ime.ti_text), cur = ime.ti_cursor > tl ? tl : ime.ti_cursor;
			after = (uint32_t)(tl - cur);
			D("text: delete_surrounding %d %u: to the end of the text, %u bytes after the cursor\n", idx,
			  len, after);
		} else
			D("text: delete_surrounding %d %u\n", idx, len);
		mb_start(&b, ime.ti_id, ZWP_TEXT_INPUT_V3_DELETE_SURROUNDING_TEXT);
		mb_u(&b, before);
		mb_u(&b, after);
		mb_send(&b, &cli);
		ti_done();
	} else if (op == TEXT_MODEL_KEYSYM) { /* (serial, time, sym, state, modifiers) */
		tm_keysym(a[2], a[3]);
	} else if (op == TEXT_MODEL_INPUT_PANEL_STATE) { /* (state) */
		D("text: input_panel_state %u\n", a[0]);
		if (!!a[0] != ime.tm_shown) {
			ime.tm_shown = !!a[0];
			ti_state();
		}
		if (!a[0])
			ime.tm_closed_at = now_s(), ime.tm_idle_at = now_s() + 0.4;
		else
			ime.tm_idle_at = 0;
	} else if (op == TEXT_MODEL_LEAVE) { /* this text_model is done, the next show makes a new one */
		D("text: text_model %u left\n", ime.tm_id);
		ime.tm_id = 0;
		ime.tm_active = ime.tm_shown = 0;
		ime.tm_closed_at = now_s();
		ti_state();
	} else if (op == TEXT_MODEL_INPUT_PANEL_RECT)
		D("text: input_panel_rect %d,%d %ux%u\n", (int)a[0], (int)a[1], a[2], a[3]);
	else
		D("text: text_model event %u\n", op);
}

/* phone typing: "<replace> <enter> <hex>" lines from <prefix>.in */
void ti_fifo_read(void)
{
	static char line[20000];
	static size_t ll;
	char buf[4096];
	ssize_t r = read(ime.ti_fifo, buf, sizeof buf);
	for (ssize_t i = 0; i < r; i++) {
		if (buf[i] != '\n') {
			if (ll < sizeof line - 1) line[ll++] = buf[i];
			continue;
		}
		line[ll] = 0;
		ll = 0;
		if (!strcmp(line, "ime hide")) {
			show_until = ime.enter_hide_at = ime.enter_at = 0;
			if (ime.tm_active) {
				tm_hide();
				ti_state();
			}
			continue;
		}
		if (!strcmp(line, "ime show")) {
			ime.enter_hide_at = 0;
			show_until = now_s() + 0.75;
			if (ime.ti_on && ime.ti_id) {
				if (!ime.tm_shown) {
					tm_show();
					ti_state();
				}
				show_until = 0;
			}
			continue;
		}
		if (!strncmp(line, "fallback ", 9)) {
			dpad_fallback(line + 9);
			continue;
		}
		unsigned kc, ks;
		if (sscanf(line, "k %u %u", &kc, &ks) == 2) { /* test input: a remote key as evdev code + state */
			D("fifo key %u %u (keyboard %u)\n", kc, ks, ime.kbd_focus);
			kc = remote_code(kc);
			if (!dpad_key(kc, ks)) {
				if (ks && (kc == KEY_ENTER || kc == KEY_OK || kc == KEY_KPENTER)) ti_ok();
				ti_key(kc, ks);
			}
			continue;
		}
		unsigned sym;
		/* test input: a key of the on-screen keyboard (XKB keysym) */
		if (sscanf(line, "s %x %u", &sym, &ks) == 2) {
			D("fifo keyboard keysym 0x%x %u\n", sym, ks);
			tm_keysym(sym, ks);
			continue;
		}
		int rep = 0, ent = 0, n = 0;
		if (sscanf(line, "%d %d %n", &rep, &ent, &n) < 2) continue;
		static char txt[10000];
		size_t tl = 0;
		for (const char *h = line + n; h[0] && h[1] && tl < sizeof txt - 1; h += 2) {
			unsigned v;
			if (sscanf(h, "%2x", &v) != 1) break;
			txt[tl++] = v;
		}
		txt[tl] = 0;
		D("text: phone input replace=%d enter=%d %zu bytes (field %s)\n", rep, ent, tl,
		  ime.ti_on ? "focused" : "not focused");
		if (!ime.ti_id || !ime.ti_on) continue;
		struct mb b;
		size_t cur = strlen(ime.ti_text);
		if (rep && cur) {
			mb_start(&b, ime.ti_id, ZWP_TEXT_INPUT_V3_DELETE_SURROUNDING_TEXT);
			mb_u(&b, ime.ti_cursor > cur ? cur : ime.ti_cursor);
			mb_u(&b, ime.ti_cursor > cur ? 0 : cur - ime.ti_cursor);
			mb_send(&b, &cli);
			ti_done();
		}
		for (size_t o = 0; o < tl;) { /* <= 1000 bytes per message, on UTF-8 boundaries */
			size_t e = o + 1000 < tl ? o + 1000 : tl;
			while (e < tl && ((unsigned char)txt[e] & 0xc0) == 0x80) e--;
			char c = txt[e];
			txt[e] = 0;
			ti_commit_str(txt + o);
			ti_done();
			txt[e] = c;
			o = e;
		}
		if (ent) {
			ti_key(KEY_ENTER, 1);
			ti_key(KEY_ENTER, 0);
			tm_hide();
			ti_state();
		}
	}
}

void ti_open(void)
{
	const char *p = getenv("XDGSHIM_TI");
	if (!cfg.text_input) return;
	if (p && *p)
		snprintf(ime.ti_prefix, sizeof ime.ti_prefix, "%s", p);
	else if (cfg.relay && strrchr(cfg.relay, '/'))
		snprintf(ime.ti_prefix, sizeof ime.ti_prefix, "%.*s/ti", (int)(strrchr(cfg.relay, '/') - cfg.relay),
		         cfg.relay);
	if (!ime.ti_prefix[0]) return;
	char f[420];
	snprintf(f, sizeof f, "%s.in", ime.ti_prefix);
	struct stat st;
	if (stat(f, &st) < 0 || !S_ISFIFO(st.st_mode)) {
		unlink(f);
		mkfifo(f, 0666);
	}
	chmod(f, 0666);
	ime.ti_fifo = open(f, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	ti_state();
	D("text: phone typing on %s (fd %d)\n", f, ime.ti_fifo);
}

/* client requests on the fake objects; never forwarded */
void ti_request(int t, uint32_t obj, uint32_t op, const uint32_t *a)
{
	struct mb b;
	uint32_t w;
	/* destroy (ZWP_TEXT_INPUT_MANAGER_V3_DESTROY == ZWP_TEXT_INPUT_V3_DESTROY == 0): the server objects stay (ids
	 * kept) */
	if (op == ZWP_TEXT_INPUT_V3_DESTROY && (t == T_TIM || t == T_TI)) {
		if (obj == ime.ti_id) {
			tm_hide();
			ime.ti_id = 0;
			ime.ti_on = 0;
			ti_state();
		}
		return; /* type kept: its events are dropped */
	}
	if (t == T_TIM) { /* get_text_input(id, seat) -> create_text_model(id) */
		if (op != ZWP_TEXT_INPUT_MANAGER_V3_GET_TEXT_INPUT) return;
		mb_start(&b, obj, TEXT_MODEL_FACTORY_CREATE_TEXT_MODEL);
		mb_u(&b, a[0]);
		mb_send(&b, &srv);
		if (ime.ti_id && ime.ti_id != a[0]) tm_hide();
		ime.tmf_obj = obj;
		settype(a[0], T_TI);
		ime.ti_id = ime.tm_id = a[0];
		ime.ti_seat = a[1];
		ime.ti_serial = 0;
		ime.ti_entered = 0;
		ime.ti_on = 0;
		ime.tm_active = ime.tm_shown = 0;
		D("text: zwp_text_input_v3 %u on seat %u\n", ime.ti_id, ime.ti_seat);
		ti_enter();
		return;
	}
	if (obj != ime.ti_id) return;
	switch (op) {
	case ZWP_TEXT_INPUT_V3_ENABLE:
		ime.ti_pend_on = 1;
		break;
	case ZWP_TEXT_INPUT_V3_DISABLE:
		ime.ti_pend_on = 0;
		break;
	case ZWP_TEXT_INPUT_V3_SET_SURROUNDING_TEXT: { /* (text, cursor, anchor) */
		const char *s = str_arg(a, &w);
		size_t sl = strnlen(s, sizeof ime.ti_text - 1);
		memcpy(ime.ti_text, s, sl);
		ime.ti_text[sl] = 0;
		ime.ti_cursor = a[w];
		ime.ti_dirty = 1;
		break;
	}
	case ZWP_TEXT_INPUT_V3_SET_CONTENT_TYPE:
		ime.ti_hint = a[0];
		ime.ti_purpose = a[1];
		break;
	case ZWP_TEXT_INPUT_V3_SET_CURSOR_RECTANGLE:
		memcpy(ime.ti_rect, a, sizeof ime.ti_rect);
		break; /* (x, y, w, h) */
	case ZWP_TEXT_INPUT_V3_COMMIT:
		ime.ti_serial++;
		ti_apply();
		break;
	}
}
