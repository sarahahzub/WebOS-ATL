// atlcbe: Android WebViews of ATL apps rendered by the TV's own web engine (LG's libcbe.so, the Chromium that
// WebAppMgr runs on) instead of a bundled WebKitGTK. A mode of the app's bin/run (atlvdec): webOS gives the app's
// luna role, which LG's media player needs for hardware video, only to the executable bin/run, so the engine and its
// subprocesses run as bin/run. atlvdec hands over to atlcbe_main() for `bin/run --atlcbe=<socket> ...` and for the
// engine's subprocesses (`--type=...`). Worked out with a probe on an LG webOS 10.3 TV.
//
// No engine headers and no link to libcbe: LG's builds don't match the public webOS OSE headers. The engine is
// dlopen()ed, functions are found by their mangled names, and the WebViewBase "subclass" is LG's base constructor
// on our memory with the primary vtable pointer swapped for a copy whose pure-virtual slots are our handlers. The
// slot layout is per engine build (layouts[] below, from WebAppMgr's BlinkWebView with vtdump.py); at start the
// helper checks that the engine's pure slots are exactly the ones the layout expects and refuses to run otherwise.
//
// Window: attached to the surface group the ATL window owns (xdgshim XDGSHIM_GROUP=<name>, layer "webview"), so it
// is shown on top of the app; focus moves with focus/unfocus. The compositor shows the layer full-screen.
//
// Control socket (unix stream, one client, lines): commands
//   load <url> | js <code> | show | hide | focus | unfocus | back | reload | ua <user agent> | ret <id> <value> | quit
// events
//   ready | started | finished <url> | failed <code> <url> | title <t> | progress <0..1> | history <canGoBack>
//   call <id> <name> <json>  (JavaScript atlBridge.call(name, args): answered by "ret <id> <value>", 5 s timeout)
//   close (window.close) | gone (renderer died) | backtop (BACK on the first page: the app handles it)
// --atlcbe=tcp: a loopback TCP control port instead, written to <data>/control.port (ATL's Java side).
// addscript <js>: run on every new document (after the bridge shim) and now (addJavascriptInterface).
// Switches (after --atlcbe=<socket>): --data=<dir> (user data, logs) --group=<name> --app-path=<dir>
//   --appid=<id> --url=<first url, optional> and any Chromium switch.
#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include <string>

typedef std::string S;

namespace {

// ---------------------------------------------------------------- engine functions (by mangled name)
#define STR "NSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE"
struct Engine {
  void (*wvb_ctor)(void*, bool, int, int);  // Chrome 79+: WebViewBase(bool alt_storage_path, int w, int h)
  void (*wvb_ctor_old)(void*, int, int);    // Chrome 53/68: WebViewBase(int w, int h)
  void (*wvb_init)(void*, const S&, const S&, const S&, const S&, const S&, bool);
  void (*wvb_init_mode)(void*, const S&, const S&, const S&, const S&, const S&, int, int, bool, int, bool);  // 68
  void (*load_url)(void*, const S&);
  void (*run_js)(void*, const S&);
  void (*viewport)(void*, int, int);
  void (*visible)(void*, bool);
  void (*focus)(void*, bool);
  void (*bg)(void*, int, int, int, int);
  void (*spatial)(void*, bool);
  void (*local_res)(void*, bool);
  void* (*web_contents)(void*);
  bool (*can_go_back)(const void*);
  void (*go_back)(void*);
  void (*reload)(void*);
  void (*set_ua)(void*, const S&, bool);
  void (*set_ua_old)(void*, const S&);
  void (*ml_created)(void*, const S&, const S&, unsigned);
  void (*ml_will_destroy)(void*, const S&);
  void** wvb_vtable;
  void (*waw_ctor)(void*);
  void (*waw_init)(void*, int, int);
  void (*waw_prop)(void*, const S&, const S&);
  void (*waw_attach_wc)(void*, void*);
  void (*waw_show)(void*);
  void (*waw_hide)(void*);
  void (*waw_attach_group)(void*, const S&, const S&);
  void (*waw_key_mask)(void*, int, bool);
  void (*waw_focus_owner)(void*);
  void (*waw_focus_layer)(void*);
  void (*ml_request)(void*, const S&, unsigned);
  void (*ml_bounds)(void*, const S&, const void*, const void*);
  void (*ml_bounds_c)(void*, const S&, const void*, const void*);
  void (*ml_crop)(void*, const S&, const void*, const void*, const void*);
  void (*ml_crop_c)(void*, const S&, const void*, const void*, const void*);
  void (*ml_prop)(void*, const S&, const S&, const S&);
  void (*ml_destroy)(void*, const S&);
  void** waw_vtable;
  void (*wom_ctor)(void*, void*);
  int (*wom_run)(void*, int, const char**);
  int (*wom_c)(int, const char**);  // webOS 4.x: plain C WebOSMain(argc, argv) -> content::ContentMain
  unsigned (*g_timeout_add)(unsigned, int (*)(void*), void*);
  unsigned (*g_idle_add)(int (*)(void*), void*);
} E;

struct Sym {
  void** dst;
  const char* name;
  int need;  // 1 required, 0 optional, 2+ = one of the group with that number is required
};
#define F(field, name) {(void**)&E.field, name, 1}
#define OPT(field, name) {(void**)&E.field, name, 0}
#define ONE(field, name, g) {(void**)&E.field, name, g}
const Sym kSyms[] = {
    ONE(wvb_ctor, "_ZN5webos11WebViewBaseC2Ebii", 2),
    ONE(wvb_ctor_old, "_ZN5webos11WebViewBaseC2Eii", 2),
    ONE(wvb_init, "_ZN5webos11WebViewBase10InitializeERK" STR "S8_S8_S8_S8_b", 3),
    ONE(wvb_init_mode, "_ZN5webos11WebViewBase10InitializeERK" STR "S8_S8_S8_S8_iibNS0_11WebViewModeEb", 3),
    F(load_url, "_ZN5webos11WebViewBase7LoadUrlERK" STR),
    F(run_js, "_ZN5webos11WebViewBase13RunJavaScriptERK" STR),
    F(viewport, "_ZN5webos11WebViewBase15SetViewportSizeEii"),
    F(visible, "_ZN5webos11WebViewBase10SetVisibleEb"),
    F(focus, "_ZN5webos11WebViewBase8SetFocusEb"),
    OPT(bg, "_ZN5webos11WebViewBase18SetBackgroundColorEiiii"),
    OPT(spatial, "_ZN5webos11WebViewBase27SetSpatialNavigationEnabledEb"),
    OPT(local_res, "_ZN5webos11WebViewBase25SetAllowLocalResourceLoadEb"),
    F(web_contents, "_ZN5webos11WebViewBase14GetWebContentsEv"),
    OPT(can_go_back, "_ZNK5webos11WebViewBase9CanGoBackEv"),
    OPT(go_back, "_ZN5webos11WebViewBase6GoBackEv"),
    OPT(reload, "_ZN5webos11WebViewBase6ReloadEv"),
    OPT(set_ua, "_ZN5webos11WebViewBase12SetUserAgentERK" STR "b"),
    OPT(set_ua_old, "_ZN5webos11WebViewBase12SetUserAgentERK" STR),
    OPT(ml_created, "_ZN5webos11WebViewBase19OnCreatedMediaLayerERK" STR "S8_j"),
    OPT(ml_will_destroy, "_ZN5webos11WebViewBase21WillDestroyMediaLayerERK" STR),
    F(wvb_vtable, "_ZTVN5webos11WebViewBaseE"),
    F(waw_ctor, "_ZN5webos16WebAppWindowBaseC1Ev"),
    F(waw_init, "_ZN5webos16WebAppWindowBase10InitWindowEii"),
    F(waw_prop, "_ZN5webos16WebAppWindowBase17SetWindowPropertyERK" STR "S8_"),
    F(waw_attach_wc, "_ZN5webos16WebAppWindowBase17AttachWebContentsEPv"),
    F(waw_show, "_ZN5webos16WebAppWindowBase4ShowEv"),
    OPT(waw_hide, "_ZN5webos16WebAppWindowBase4HideEv"),
    F(waw_attach_group, "_ZN5webos16WebAppWindowBase19AttachToWindowGroupERK" STR "S8_"),
    OPT(waw_focus_owner, "_ZN5webos16WebAppWindowBase21FocusWindowGroupOwnerEv"),
    OPT(waw_key_mask, "_ZN5webos16WebAppWindowBase10SetKeyMaskENS_12WebOSKeyMaskEb"),
    OPT(waw_focus_layer, "_ZN5webos16WebAppWindowBase21FocusWindowGroupLayerEv"),
    OPT(ml_request, "_ZN5webos16WebAppWindowBase17RequestMediaLayerERK" STR "j"),
    OPT(ml_bounds, "_ZN5webos16WebAppWindowBase22UpdateMediaLayerBoundsERK" STR "RKN3gfx4RectESC_"),
    OPT(ml_bounds_c, "_ZN5webos16WebAppWindowBase28UpdateMediaLayerBoundsCustomERK" STR "RKN3gfx4RectESC_"),
    OPT(ml_crop, "_ZN5webos16WebAppWindowBase21UpdateMediaCropBoundsERK" STR "RKN3gfx4RectESC_SC_"),
    OPT(ml_crop_c, "_ZN5webos16WebAppWindowBase27UpdateMediaCropBoundsCustomERK" STR "RKN3gfx4RectESC_SC_"),
    OPT(ml_prop, "_ZN5webos16WebAppWindowBase16SetMediaPropertyERK" STR "S8_S8_"),
    OPT(ml_destroy, "_ZN5webos16WebAppWindowBase17DestroyMediaLayerERK" STR),
    F(waw_vtable, "_ZTVN5webos16WebAppWindowBaseE"),
    ONE(wom_ctor, "_ZN5webos9WebOSMainC1EPNS_17WebOSMainDelegateE", 4),
    OPT(wom_run, "_ZN5webos9WebOSMain3RunEiPPKc"),
    ONE(wom_c, "WebOSMain", 4),
    F(g_timeout_add, "g_timeout_add"),
    F(g_idle_add, "g_idle_add"),
};
#undef F
#undef OPT
#undef ONE

// ---------------------------------------------------------------- log, client
FILE* g_log = stderr;
double g_t0;
pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;

double now_ms() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

void logf(const char* fmt, ...) {
  pthread_mutex_lock(&g_mu);
  fprintf(g_log, "atlcbe %7.0f ms: ", now_ms() - g_t0);
  va_list ap;
  va_start(ap, fmt);
  vfprintf(g_log, fmt, ap);
  va_end(ap);
  fputc('\n', g_log);
  fflush(g_log);
  pthread_mutex_unlock(&g_mu);
}

int g_client = -1;
pthread_mutex_t g_client_mu = PTHREAD_MUTEX_INITIALIZER;

// one event line to the client; newlines in the payload become spaces. Any length: a JavaScript bridge call carries
// its arguments here (Zoomi's setJsAppInfo is over 8 KB; a fixed 8 KB buffer cut it and Java's JSON parse failed).
void emit(const char* fmt, ...) {
  va_list ap, ap2;
  va_start(ap, fmt);
  va_copy(ap2, ap);
  int n = vsnprintf(nullptr, 0, fmt, ap);
  va_end(ap);
  char* b = n < 0 ? nullptr : (char*)malloc((size_t)n + 2);
  if (!b) {
    va_end(ap2);
    return;
  }
  vsnprintf(b, (size_t)n + 1, fmt, ap2);
  va_end(ap2);
  for (int i = 0; i < n; ++i)
    if (b[i] == '\n' || b[i] == '\r')
      b[i] = ' ';
  b[n++] = '\n';
  pthread_mutex_lock(&g_client_mu);
  if (g_client >= 0) {
    for (int off = 0; off < n;) {
      ssize_t w = write(g_client, b + off, n - off);
      if (w <= 0) {
        logf("client write failed: %s", strerror(errno));
        break;
      }
      off += (int)w;
    }
  }
  pthread_mutex_unlock(&g_client_mu);
  free(b);
}

// ---------------------------------------------------------------- options, state
struct {
  const char* sock = nullptr;
  const char* data = "/tmp";
  const char* group = nullptr;
  const char* app_path = "/tmp";
  const char* appid = "atlcbe";
  const char* url = nullptr;
  int bridge_port = 0;
} O;

void* g_view = nullptr;
pthread_mutex_t g_scripts_mu = PTHREAD_MUTEX_INITIALIZER;
S g_scripts;  // "addscript" scripts, run on every new document after the bridge shim (addJavascriptInterface)
void* g_win = nullptr;
bool g_shown = false;
const char* cs(const S* s) { return s ? s->c_str() : ""; }

// ---------------------------------------------------------------- WebViewBase handlers (pure slots + media layers)
void h_progress(void*, double p) { emit("progress %.2f", p); }
void h_nop(void*) {}
int h_zero(void*) { return 0; }  // a pure slot no layout names: returns 0/false, ignores its arguments
void h_gone(void*) { emit("gone"); }
void h_backtop(void*) { emit("backtop"); }  // DidHistoryBackOnTopPage: BACK on the first page goes to the app
void h_title(void*, const S* t) { emit("title %s", cs(t)); }
void h_history(void* self) { emit("history %d", E.can_go_back && E.can_go_back(self) ? 1 : 0); }
void h_close(void*) { emit("close"); }
bool h_error_page(void*, bool, int code, const S* url, const S*) {
  logf("error page %d %s", code, cs(url));
  return false;
}
bool h_false(void*) { return false; }
void h_started(void*) { emit("started"); }
void h_finished(void*, const S* url) { emit("finished %s", cs(url)); }
void h_failed(void*, const S* url, int code, const S*) { emit("failed %d %s", code, cs(url)); }
void h_render_created(void*, int pid) { logf("renderer pid %d", pid); }
void h_clear_window(void* self) {
  char js[2048];
  // BACK (webOS keyCode 461, "GoBack"/"BrowserBack") goes to the Android app as on a phone, where the Activity gets
  // BACK before its WebView: the page never sees it; the app's onBackPressed decides (its own page back, close).
  snprintf(js, sizeof js,
           "window.atlBridge={call:function(n,a){try{var x=new XMLHttpRequest();"
           "x.open('POST','http://127.0.0.1:%d/call/'+encodeURIComponent(n),false);"
           "x.send(JSON.stringify(a===undefined?null:a));return x.responseText;}catch(e){return null;}}};"
           "if(!window.__atlBack){window.__atlBack=1;var b=function(e){if(e.keyCode==461||e.key=='GoBack'||"
           "e.key=='BrowserBack'){e.preventDefault();e.stopImmediatePropagation();"
           "if(e.type=='keydown'&&!e.repeat)atlBridge.call('__back',null);}};"
           "window.addEventListener('keydown',b,true);window.addEventListener('keyup',b,true);}",
           O.bridge_port);
  pthread_mutex_lock(&g_scripts_mu);
  S all = S(js) + g_scripts;
  pthread_mutex_unlock(&g_scripts_mu);
  E.run_js(self, all);
}
bool h_mouse_onoff(const void*) { return false; }
void h_error_state(void*, bool) {}
void h_bc_command(void*, const S* c, const void*) { logf("browser_control command %s", cs(c)); }
void h_bc_function(void*, const S* c, const void*, S*) { logf("browser_control function %s", cs(c)); }
void h_ml_request(void*, const S* id, unsigned t) {
  if (g_win && E.ml_request) E.ml_request(g_win, *id, t);
}
void h_ml_bounds(void*, const S* id, const void* a, const void* b) {
  if (g_win && E.ml_bounds) E.ml_bounds(g_win, *id, a, b);
}
void h_ml_bounds_c(void*, const S* id, const void* a, const void* b) {
  if (g_win && E.ml_bounds_c) E.ml_bounds_c(g_win, *id, a, b);
}
void h_ml_crop(void*, const S* id, const void* a, const void* b, const void* c) {
  if (g_win && E.ml_crop) E.ml_crop(g_win, *id, a, b, c);
}
void h_ml_crop_c(void*, const S* id, const void* a, const void* b, const void* c) {
  if (g_win && E.ml_crop_c) E.ml_crop_c(g_win, *id, a, b, c);
}
void h_ml_prop(void*, const S* id, const S* n, const S* v) {
  if (g_win && E.ml_prop) E.ml_prop(g_win, *id, *n, *v);
}
void h_ml_destroy(void*, const S* id) {
  if (g_win && E.ml_destroy) E.ml_destroy(g_win, *id);
}
void w_ml_created(void*, const S* id, const S* w, unsigned t) {
  if (g_view && E.ml_created) E.ml_created(g_view, *id, *w, t);
}
void w_ml_will_destroy(void*, const S* id) {
  if (g_view && E.ml_will_destroy) E.ml_will_destroy(g_view, *id);
}

// ---------------------------------------------------------------- engine layouts
struct Slot {
  int index;
  void* fn;
};
struct Layout {
  const char* name;
  int vt_words;      // words of _ZTVN5webos11WebViewBaseE, incl. offset-to-top and typeinfo
  int primary;       // slots in the primary group
  bool single;       // no secondary vtable groups (webOS 4.x: WebViewBase has one base)
  int pure[24];      // the base's pure-virtual slots (must match exactly), -1 ends
  Slot slots[40];    // our handlers, {-1} ends
  int win_words;     // words of _ZTVN5webos16WebAppWindowBaseE
  int win_ml_created, win_ml_will_destroy;  // WebAppWindowBase slots
};
// webOS 10.3.x, Chrome 120.0.6099.270 (43UR7500PSC); from WAM's BlinkWebView (libWebAppMgr.so)
// One entry per webOS engine build, generated by genlayouts.py from vtdump.py outputs (WebAppMgr's BlinkWebView
// names the slots). Only "10.3.1" (= the 43UR7500's 10.3.2, Chrome 120) is tested on a TV.
const Layout kLayouts[] = {
#include "layouts.inc"
};
const Layout* g_layout = nullptr;
void* g_vt[128];
void* g_wvt[64];

// the engine's layout: the base vtable's pure slots and the end of its primary group identify it
const Layout* detect() {
  void* pure = dlsym(RTLD_DEFAULT, "__cxa_pure_virtual");
  void** vt = E.wvb_vtable;
  for (const Layout& L : kLayouts) {
    bool ok = L.single || ((intptr_t)vt[2 + L.primary] < 0 && (intptr_t)vt[2 + L.primary] > -64);  // next group
    for (int i = 0; ok && i < L.primary; ++i) {
      bool want = false;
      for (int k = 0; L.pure[k] >= 0; ++k)
        want |= L.pure[k] == i;
      ok = (vt[2 + i] == pure) == want;
    }
    if (ok)
      return &L;
  }
  int npure = 0;
  for (int i = 0; i < 128 && !((intptr_t)vt[2 + i] < 0 && (intptr_t)vt[2 + i] > -64); ++i)
    npure += vt[2 + i] == pure;
  logf("unknown engine layout (%d pure slots in WebViewBase): not supported", npure);
  return nullptr;
}

void* new_view() {
  void* p = calloc(1, 1024);  // WAM allocates 92 bytes for BlinkWebView (base + its fields)
  if (E.wvb_ctor)
    E.wvb_ctor(p, false, 1920, 1080);
  else
    E.wvb_ctor_old(p, 1920, 1080);
  memcpy(g_vt, E.wvb_vtable, g_layout->vt_words * sizeof(void*));
  for (const Slot* s = g_layout->slots; s->index >= 0; ++s)
    g_vt[2 + s->index] = s->fn;
  *(void**)p = &g_vt[2];
  return p;
}

void* new_window() {
  void* w = calloc(1, 4096);
  E.waw_ctor(w);
  memcpy(g_wvt, E.waw_vtable, g_layout->win_words * sizeof(void*));
  if (g_layout->win_ml_created >= 0)
    g_wvt[2 + g_layout->win_ml_created] = (void*)w_ml_created;
  if (g_layout->win_ml_will_destroy >= 0)
    g_wvt[2 + g_layout->win_ml_will_destroy] = (void*)w_ml_will_destroy;
  *(void**)w = &g_wvt[2];
  E.waw_init(w, 1920, 1080);
  E.waw_prop(w, S("_WEBOS_WINDOW_TYPE"), S("_WEBOS_WINDOW_TYPE_CARD"));
  E.waw_prop(w, S("appId"), S(O.appid));
  E.waw_prop(w, S("_WEBOS_ACCESS_POLICY_KEYS_BACK"), S("true"));  // BACK goes to the page/app, not LSM
  // Chromium's window takes keys by its key mask, and the default mask has no HOME/BACK/EXIT (WAM sets BACK for
  // its apps the same way): without it BACK never reached the page (TV: neither keydown 461 nor the app's BACK)
  if (E.waw_key_mask)
    E.waw_key_mask(w, 2 /* webos::KEY_MASK_BACK */, true);
  if (O.group) {
    E.waw_attach_group(w, S(O.group), S("webview"));
    logf("window attached to surface group %s, layer webview", O.group);
  }
  return w;
}

// ---------------------------------------------------------------- commands (UI thread)
// ATLCBE_SHOWN=<file> (run.sh; xdgshim XDGSHIM_SHOWN writes it when the ATL window is first on screen). A layer
// window shown before its owner is on screen ends up under the owner. Without the variable, or after 15 s, show.
bool g_show_wanted = false, g_owner_waiting = false, g_owner_seen = false;
double g_owner_wait_t0 = 0;
bool owner_on_screen() {
  const char* f = getenv("ATLCBE_SHOWN");
  if (g_owner_seen || !f || !*f)
    return true;
  if (access(f, F_OK) == 0 || (g_owner_waiting && now_ms() - g_owner_wait_t0 > 15000))
    g_owner_seen = true;
  return g_owner_seen;
}
int run_cmd(void* p);
int owner_wait(void*) {
  if (!owner_on_screen())
    return 1;  // again in 100 ms
  g_owner_waiting = false;
  logf("app window on screen after %.0f ms%s", now_ms() - g_owner_wait_t0, g_show_wanted ? ": show" : " (show dropped)");
  if (g_show_wanted)
    run_cmd(strdup("show"));
  return 0;
}

struct Cmd {
  char* line;
};
int run_cmd(void* p) {
  char* line = (char*)p;
  char* arg = strchr(line, ' ');
  if (arg)
    *arg++ = 0;
  else
    arg = (char*)"";
  logf("cmd %s %.200s", line, arg);
  if (!strcmp(line, "load")) {
    E.load_url(g_view, S(arg));
  } else if (!strcmp(line, "addscript")) {
    pthread_mutex_lock(&g_scripts_mu);
    g_scripts += S(arg) + ";\n";
    pthread_mutex_unlock(&g_scripts_mu);
    E.run_js(g_view, S(arg));  // and into the current document
  } else if (!strcmp(line, "bg")) {  // bg <argb hex>: WebView.setBackgroundColor (0: transparent, the app shows through)
    unsigned c = (unsigned)strtoul(arg, nullptr, 16);
    if (E.bg)
      E.bg(g_view, (c >> 16) & 0xff, (c >> 8) & 0xff, c & 0xff, (c >> 24) & 0xff);
  } else if (!strcmp(line, "js")) {
    E.run_js(g_view, S(arg));
  } else if ((!strcmp(line, "show") || !strcmp(line, "focus")) && !owner_on_screen()) {
    // the owner (ATL window) is not on screen yet: show once it is (owner_wait), else this window ends up under it
    g_show_wanted = true;
    if (!g_owner_waiting) {
      g_owner_waiting = true;
      g_owner_wait_t0 = now_ms();
      logf("show waits for the app window (%s)", getenv("ATLCBE_SHOWN"));
      E.g_timeout_add(100, owner_wait, nullptr);
    }
  } else if (!strcmp(line, "show") || !strcmp(line, "focus")) {
    if (!g_win) {
      g_win = new_window();
      E.waw_attach_wc(g_win, E.web_contents(g_view));
    }
    E.waw_show(g_win);
    E.visible(g_view, true);
    g_shown = true;
    if (!strcmp(line, "focus") || O.group) {
      if (O.group && E.waw_focus_layer)
        E.waw_focus_layer(g_win);
      E.focus(g_view, true);
    }
  } else if (!strcmp(line, "hide") || !strcmp(line, "unfocus")) {
    if (!strcmp(line, "hide"))
      g_show_wanted = false;  // a show still waiting for the app window is dropped
    if (g_win && O.group && E.waw_focus_owner)
      E.waw_focus_owner(g_win);
    E.focus(g_view, false);
    if (!strcmp(line, "hide") && g_win) {
      if (E.waw_hide) E.waw_hide(g_win);
      E.visible(g_view, false);
      g_shown = false;
    }
  } else if (!strcmp(line, "back")) {
    if (E.can_go_back && E.go_back && E.can_go_back(g_view))
      E.go_back(g_view);
  } else if (!strcmp(line, "reload")) {
    if (E.reload) E.reload(g_view);
  } else if (!strcmp(line, "ua")) {
    if (E.set_ua)
      E.set_ua(g_view, S(arg), false);
    else if (E.set_ua_old)
      E.set_ua_old(g_view, S(arg));
  } else if (!strcmp(line, "quit")) {
    logf("quit");
    _exit(0);
  }
  free(line);
  return 0;
}

// answers to JavaScript bridge calls: "ret <id> <value>"
pthread_mutex_t g_ret_mu = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t g_ret_cv = PTHREAD_COND_INITIALIZER;
unsigned g_ret_id = 0;
S g_ret_val;

void* client_thread(void*) {
  int ls;
  if (!strcmp(O.sock, "tcp")) {  // ATL's Java side (no unix sockets in libcore): loopback TCP, port in control.port
    ls = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t al = sizeof a;
    if (bind(ls, (struct sockaddr*)&a, sizeof a) || listen(ls, 2) || getsockname(ls, (struct sockaddr*)&a, &al)) {
      logf("control port: %s", strerror(errno));
      return nullptr;
    }
    char pf[600], tmp[620];
    snprintf(pf, sizeof pf, "%s/control.port", O.data);
    snprintf(tmp, sizeof tmp, "%s.tmp", pf);
    FILE* f = fopen(tmp, "w");
    if (f) {
      fprintf(f, "%d\n", ntohs(a.sin_port));
      fclose(f);
      rename(tmp, pf);
    }
    logf("control port 127.0.0.1:%d", ntohs(a.sin_port));
  } else {
    ls = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un a = {};
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof a.sun_path, "%s", O.sock);
    unlink(O.sock);
    if (bind(ls, (struct sockaddr*)&a, sizeof a) || listen(ls, 2)) {
      logf("control socket %s: %s", O.sock, strerror(errno));
      return nullptr;
    }
    chmod(O.sock, 0666);
    logf("control socket %s", O.sock);
  }
  for (;;) {
    int c = accept(ls, nullptr, nullptr);
    if (c < 0)
      continue;
    pthread_mutex_lock(&g_client_mu);
    if (g_client >= 0)
      close(g_client);
    g_client = c;
    pthread_mutex_unlock(&g_client_mu);
    emit("ready");
    S buf;
    char b[4096];
    ssize_t n;
    while ((n = read(c, b, sizeof b)) > 0) {
      buf.append(b, n);
      size_t nl;
      while ((nl = buf.find('\n')) != S::npos) {
        S line = buf.substr(0, nl);
        buf.erase(0, nl + 1);
        if (line.compare(0, 4, "ret ") == 0) {
          char* end = nullptr;
          unsigned id = (unsigned)strtoul(line.c_str() + 4, &end, 10);
          pthread_mutex_lock(&g_ret_mu);
          g_ret_id = id;
          g_ret_val = (end && *end == ' ') ? S(end + 1) : S();
          pthread_cond_broadcast(&g_ret_cv);
          pthread_mutex_unlock(&g_ret_mu);
        } else if (!line.empty()) {
          E.g_idle_add(run_cmd, strdup(line.c_str()));
        }
      }
    }
    logf("client gone");
  }
  return nullptr;
}

// ---------------------------------------------------------------- JavaScript -> native bridge (127.0.0.1)
void* bridge_thread(void* arg) {
  int s = (int)(intptr_t)arg;
  // the request grows as needed (bridge arguments can be large), up to 16 MB
  static size_t cap = 65536;
  static char* req = (char*)malloc(cap);
  static unsigned next_id = 1;
  for (;;) {
    int c = accept(s, nullptr, nullptr);
    if (c < 0)
      continue;
    size_t len = 0, want = 0;
    char* hdr_end = nullptr;
    for (;;) {
      if (len + 1 >= cap && cap < (16u << 20)) {
        size_t off = hdr_end ? (size_t)(hdr_end - req) : 0;
        char* r = (char*)realloc(req, cap * 2);
        if (!r)
          break;
        req = r;
        cap *= 2;
        if (hdr_end)
          hdr_end = req + off;
      }
      ssize_t n = read(c, req + len, cap - 1 - len);
      if (n <= 0)
        break;
      len += n;
      req[len] = 0;
      if (!hdr_end && (hdr_end = strstr(req, "\r\n\r\n"))) {
        char* cl = strcasestr(req, "\r\ncontent-length:");
        want = (hdr_end - req) + 4 + (cl && cl < hdr_end ? (size_t)atoi(cl + 17) : 0);
      }
      if ((hdr_end && len >= want) || (len >= cap - 1 && cap >= (16u << 20)))
        break;
    }
    S answer;
    if (strncmp(req, "OPTIONS", 7) != 0) {
      char name[256] = "?";
      char* p = strstr(req, " /call/");
      if (p) {
        char* e = strchr(p + 7, ' ');
        size_t k = e ? (size_t)(e - p - 7) : 0;
        if (k >= sizeof name)
          k = sizeof name - 1;
        memcpy(name, p + 7, k);
        name[k] = 0;
      }
      unsigned id = __sync_fetch_and_add(&next_id, 1);
      if (!strcmp(name, "__back")) {  // the page's BACK key: the app's onBackPressed (CbeEngine "backtop")
        logf("BACK from the page: to the app");
        emit("backtop");
        id = 0;
      } else
        emit("call %u %s %s", id, name, hdr_end ? hdr_end + 4 : "null");
      struct timespec dl;
      clock_gettime(CLOCK_REALTIME, &dl);
      dl.tv_sec += 5;
      pthread_mutex_lock(&g_ret_mu);
      while (id && g_ret_id != id && pthread_cond_timedwait(&g_ret_cv, &g_ret_mu, &dl) == 0) {
      }
      if (id && g_ret_id == id)
        answer = g_ret_val;
      pthread_mutex_unlock(&g_ret_mu);
    }
    char head[400];
    int hn = snprintf(head, sizeof head,
                      "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nAccess-Control-Allow-Origin: *\r\n"
                      "Access-Control-Allow-Headers: *\r\nAccess-Control-Allow-Private-Network: true\r\n"
                      "Content-Length: %zu\r\nConnection: close\r\n\r\n",
                      answer.size());
    if (write(c, head, hn) == hn && !answer.empty() && write(c, answer.data(), answer.size()) < 0)
      logf("bridge write: %s", strerror(errno));
    close(c);
  }
  return nullptr;
}

// the app (ATL) started us: when it goes, so do we (the engine holds ~125 MB)
pid_t g_parent = 0;
void* parent_watch(void*) {
  for (;;) {
    sleep(2);
    if (getppid() != g_parent) {
      logf("parent %d gone: exiting", (int)g_parent);
      _exit(0);
    }
  }
  return nullptr;
}

int start_bridge() {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  socklen_t al = sizeof a;
  if (bind(s, (struct sockaddr*)&a, sizeof a) || listen(s, 8) || getsockname(s, (struct sockaddr*)&a, &al))
    return 0;
  pthread_t t;
  pthread_create(&t, nullptr, bridge_thread, (void*)(intptr_t)s);
  return ntohs(a.sin_port);
}

// ---------------------------------------------------------------- start-up
int create_view(void*) {
  g_view = new_view();
  if (E.wvb_init)
    E.wvb_init(g_view, S(O.appid), S(O.app_path), S("default"), S(""), S(""), false);
  else
    E.wvb_init_mode(g_view, S(O.appid), S(O.app_path), S("default"), S(""), S(""), 1920, 1080, false, 0, false);
  E.viewport(g_view, 1920, 1080);
  if (E.bg) E.bg(g_view, 255, 255, 255, 0xFF);
  if (E.local_res) E.local_res(g_view, true);
  if (E.spatial) E.spatial(g_view, true);
  logf("view ready (%s), bridge port %d", g_layout->name, O.bridge_port);
  if (O.url)
    E.load_url(g_view, S(O.url));
  pthread_t t;
  pthread_create(&t, nullptr, client_thread, nullptr);
  return 0;
}

void d_about_to_create(void*) { E.g_timeout_add(50, create_view, nullptr); }
void* g_dvt[3] = {nullptr, nullptr, (void*)d_about_to_create};  // LG's WebOSMainDelegate: one virtual
struct {
  void** vptr;
} g_delegate = {&g_dvt[2]};

bool load_engine() {
  void* h = dlopen("libcbe.so", RTLD_NOW | RTLD_GLOBAL);
  if (!h) {
    logf("dlopen libcbe.so: %s", dlerror());
    return false;
  }
  bool ok = true;
  bool group_ok[8] = {};
  for (const Sym& s : kSyms) {
    *s.dst = dlsym(RTLD_DEFAULT, s.name);
    if (*s.dst && s.need >= 2)
      group_ok[s.need] = true;
    if (!*s.dst && s.need == 1) {
      logf("engine function missing: %s", s.name);
      ok = false;
    }
  }
  for (int g = 2; g < 5; ++g)
    if (!group_ok[g]) {
      logf("engine: no variant of required function group %d", g);
      ok = false;
    }
  return ok;
}

bool opt(const char* a, const char* name, const char** out) {
  size_t n = strlen(name);
  if (strncmp(a, name, n) || a[n] != '=')
    return false;
  *out = a + n + 1;
  return true;
}

}  // namespace

extern "C" __attribute__((visibility("default"))) int atlcbe_main(int argc, char** argv) {
  g_t0 = now_ms();
  // libcbe.so exports its own malloc/realloc/free. Linked in (WebAppMgr, the probe) it comes before libc in the
  // symbol search order and every library uses it; dlopen()ed late, glibc's realloc gets libcbe's blocks and the
  // browser process dies in __realloc (TV 2026-12-02). So run again as the same exe (bin/run keeps the luna role)
  // with libcbe preloaded; the engine's subprocesses inherit LD_PRELOAD.
  if (!getenv("ATLCBE_PRELOADED")) {
    // the engine talks to LG's compositor itself: started by ATL it inherits the app's WAYLAND_DISPLAY, xdgshim's
    // proxy socket, which rewrites ATL's windows and broke the engine window (Zoomi on the TV: page never shown).
    // ATLCBE_WAYLAND_DISPLAY overrides; the default is the compositor's socket in XDG_RUNTIME_DIR (/tmp/xdg).
    const char* wd = getenv("ATLCBE_WAYLAND_DISPLAY");
    setenv("WAYLAND_DISPLAY", wd && *wd ? wd : "wayland-0", 1);
    static char pre[1024], exe[512];
    const char* old = getenv("LD_PRELOAD");
    snprintf(pre, sizeof pre, "/usr/lib/libcbe.so%s%s", old && *old ? ":" : "", old && *old ? old : "");
    setenv("LD_PRELOAD", pre, 1);
    setenv("ATLCBE_PRELOADED", "1", 1);
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    exe[n > 0 ? n : 0] = 0;
    execv(exe, argv);
    fprintf(stderr, "atlcbe: re-exec %s: %s\n", exe, strerror(errno));
    return 127;
  }
  static char wom[256];
  bool child = false;
  for (int i = 1; i < argc; ++i)
    child |= !strncmp(argv[i], "--type=", 7);
  if (!load_engine())
    return 3;
  if (child) {  // engine subprocess (renderer, utility)
    if (!E.wom_ctor || !E.wom_run)
      return E.wom_c(argc, (const char**)argv);
    E.wom_ctor(wom, &g_delegate);
    return E.wom_run(wom, argc, (const char**)argv);
  }
  static const char* args[160];
  int na = 0;
  args[na++] = argv[0];
  for (int i = 1; i < argc && na < 120; ++i) {
    const char* a = argv[i];
    if (opt(a, "--atlcbe", &O.sock) || opt(a, "--data", &O.data) || opt(a, "--group", &O.group) ||
        opt(a, "--app-path", &O.app_path) || opt(a, "--appid", &O.appid) || opt(a, "--url", &O.url))
      continue;
    args[na++] = a;
  }
  static char logp[600], ud[600], a_ud[620], a_sub[600];
  snprintf(logp, sizeof logp, "%s/atlcbe.log", O.data);
  mkdir(O.data, 0777);
  FILE* f = fopen(logp, "a");
  if (f)
    g_log = f;
  g_layout = detect();
  if (!g_layout)
    return 4;
  logf("engine layout %s, socket %s, group %s", g_layout->name, O.sock ? O.sock : "-", O.group ? O.group : "-");
  if (!O.sock) {
    logf("no --atlcbe=<socket>");
    return 2;
  }
  O.bridge_port = start_bridge();
  g_parent = getppid();
  pthread_t pw;
  pthread_create(&pw, nullptr, parent_watch, nullptr);
  snprintf(ud, sizeof ud, "%s/user-data", O.data);
  mkdir(ud, 0777);
  snprintf(a_ud, sizeof a_ud, "--user-data-dir=%s", ud);
  static char exe[512];
  ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
  exe[n > 0 ? n : 0] = 0;
  snprintf(a_sub, sizeof a_sub, "--browser-subprocess-path=%s", exe);
  // WebAppMgr's switches (TV /proc/<WebAppMgr>/cmdline), the subset a single web view needs
  const char* sw[] = {a_ud, a_sub, "--no-sandbox", "--no-zygote", "--in-process-gpu", "--ozone-platform=wayland",
                      "--disable-extensions", "--noerrdialogs", "--enable-gpu-rasterization",
                      "--disable-oop-rasterization", "--num-raster-threads=1", "--force-gpu-mem-available-mb=250",
                      "--ignore-gpu-blacklist", "--enable-threaded-compositing", "--enable-neva-ime",
                      "--autoplay-policy=no-user-gesture-required", "--force-low-end-device-mode",
                      "--enable-features=NetworkServiceInProcess2", "--user-agent-suffix=SmartTV"};
  for (const char* s : sw)
    args[na++] = s;
  args[na] = nullptr;
  setenv("EGL_PLATFORM", "wayland", 1);
  setenv("XDG_RUNTIME_DIR", "/tmp/xdg", 0);
  int rc;
  if (E.wom_ctor && E.wom_run) {
    E.wom_ctor(wom, &g_delegate);
    rc = E.wom_run(wom, na, args);
  } else {
    // webOS 4.x: plain C WebOSMain, no delegate; the view is made once the engine's glib UI loop runs (untested)
    E.g_timeout_add(500, create_view, nullptr);
    rc = E.wom_c(na, args);
  }
  logf("engine ended (%d)", rc);
  return rc;
}
