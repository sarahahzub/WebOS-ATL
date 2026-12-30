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
//   aborted <url> (a navigation the engine dropped: a link to a scheme it cannot open lands here)
//   call <id> <name> <json>  (JavaScript atlBridge.call(name, args): answered by "ret <id> <value>", 5 s timeout)
//   close (window.close) | gone (renderer died) | backtop (BACK on the first page: the app handles it)
// --atlcbe=tcp: a loopback TCP control port instead, written to <data>/control.port (ATL's Java side).
// addscript <js>: run on every new document (after the bridge shim) and now (addJavascriptInterface).
// Switches (after --atlcbe=<socket>): --data=<dir> (user data, logs) --group=<name> --app-path=<dir>
//   --appid=<id> --url=<first url, optional> and any Chromium switch.
//
// Diagnostics (<data>/atlcbe.log, in the app's problem report as webview-helper.log): each start-up step once, a
// check of the engine's vtable sizes against the layout, which WebOSMainDelegate slots the engine calls, and on a
// crash of the helper or an engine subprocess the signal, registers, the code addresses on the stack with their
// library offsets and nearest exported names, the thread and the last step. ATLCBE_DEBUG=1 (the manager's "Extra
// logging") adds Chromium's own info logs to cbe.log; ATLCBE_CRASH_TEST=<step text> crashes at that step (to test
// the report).
#include <arpa/inet.h>
#include <ctype.h>
#include <cxxabi.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#include <string>

typedef std::string S;

namespace {

// ---------------------------------------------------------------- engine functions (by mangled name)
#define STR "NSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE"
struct Engine {
  void (*wvb_ctor)(void*, bool, int, int);  // Chrome 79+: WebViewBase(bool alt_storage_path, int w, int h)
  void (*wvb_ctor_old)(void*, int, int);    // Chrome 68: WebViewBase(int w, int h)
  void (*wvb_ctor_default)(void*);          // webOS 4.5 / Chrome 53: WebViewBase()
  void (*wvb_init)(void*, const S&, const S&, const S&, const S&, const S&, bool);
  void (*wvb_init_mode)(void*, const S&, const S&, const S&, const S&, const S&, int, int, bool, int, bool);  // 68
  void (*wvb_init_4x)(void*, const S&, const S&, const S&, const S&, const S&, int, int, bool, bool);  // webOS 4.5 / Chrome 53
  void (*load_url)(void*, const S&);
  void (*run_js)(void*, const S&);
  void (*viewport)(void*, int, int);
  void (*visible)(void*, bool);
  void (*focus)(void*, bool);
  void (*bg)(void*, int, int, int, int);
  void (*spatial)(void*, bool);
  void (*local_res)(void*, bool);
  void (*multi_windows)(void*, bool);
  void* (*web_contents)(void*);
  bool (*can_go_back)(const void*);
  void (*go_back)(void*);
  void (*reload)(void*);
  void (*set_ua)(void*, const S&, bool);
  void (*set_ua_old)(void*, const S&);
  void* (*profile)();              // WebViewProfile::GetDefaultProfile(), the one a WebViewBase uses
  void (*profile_flush)(void*);    // its cookies to user-data/Cookies now, not within 30 s
  void (*profile_remove)(void*, int);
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
    ONE(wvb_ctor_default, "_ZN5webos11WebViewBaseC2Ev", 2),
    ONE(wvb_init, "_ZN5webos11WebViewBase10InitializeERK" STR "S8_S8_S8_S8_b", 3),
    ONE(wvb_init_mode, "_ZN5webos11WebViewBase10InitializeERK" STR "S8_S8_S8_S8_iibNS0_11WebViewModeEb", 3),
    ONE(wvb_init_4x, "_ZN5webos11WebViewBase10InitializeERK" STR "S8_S8_S8_S8_iibb", 3),
    F(load_url, "_ZN5webos11WebViewBase7LoadUrlERK" STR),
    F(run_js, "_ZN5webos11WebViewBase13RunJavaScriptERK" STR),
    F(viewport, "_ZN5webos11WebViewBase15SetViewportSizeEii"),
    F(visible, "_ZN5webos11WebViewBase10SetVisibleEb"),
    F(focus, "_ZN5webos11WebViewBase8SetFocusEb"),
    OPT(bg, "_ZN5webos11WebViewBase18SetBackgroundColorEiiii"),
    OPT(spatial, "_ZN5webos11WebViewBase27SetSpatialNavigationEnabledEb"),
    OPT(local_res, "_ZN5webos11WebViewBase25SetAllowLocalResourceLoadEb"),
    OPT(multi_windows, "_ZN5webos11WebViewBase26SetSupportsMultipleWindowsEb"),
    F(web_contents, "_ZN5webos11WebViewBase14GetWebContentsEv"),
    OPT(can_go_back, "_ZNK5webos11WebViewBase9CanGoBackEv"),
    OPT(go_back, "_ZN5webos11WebViewBase6GoBackEv"),
    OPT(reload, "_ZN5webos11WebViewBase6ReloadEv"),
    OPT(set_ua, "_ZN5webos11WebViewBase12SetUserAgentERK" STR "b"),
    OPT(set_ua_old, "_ZN5webos11WebViewBase12SetUserAgentERK" STR),
    OPT(profile, "_ZN5webos14WebViewProfile17GetDefaultProfileEv"),
    OPT(profile_flush, "_ZN5webos14WebViewProfile16FlushCookieStoreEv"),
    OPT(profile_remove, "_ZN5webos14WebViewProfile18RemoveBrowsingDataEi"),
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
const char* g_role = nullptr;  // an engine subprocess: its --type (renderer, utility ...); the browser: null

double now_ms() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

void logf(const char* fmt, ...) {
  pthread_mutex_lock(&g_mu);
  if (g_role)
    fprintf(g_log, "atlcbe %7.0f ms [%s %d]: ", now_ms() - g_t0, g_role, (int)getpid());
  else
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
// a URL's scheme for the log ("myapp"), never the rest: a sign-in redirect carries its one-time code in the URL
S scheme_of(const S* url) {
  S u = url ? *url : S();
  size_t c = u.find(':');
  return c == S::npos || c > 32 ? S("?") : u.substr(0, c);
}
bool web_scheme(const S& s) {
  return s == "http" || s == "https" || s == "file" || s == "data" || s == "about" || s == "blob" || s == "chrome";
}
void h_failed(void*, const S* url, int code, const S*) {
  S sc = scheme_of(url);
  if (!web_scheme(sc))
    logf("load failed (%d): a %s: link, to the app", code, sc.c_str());
  emit("failed %d %s", code, cs(url));
}
// DidStartNavigation / DidFinishNavigation (url, main frame): the engine drops a link to a scheme it has no handler
// for without a failed or aborted load (seen on webOS 10.3: only these two name it, the start for a page's own
// navigation, the finish with the target of a server redirect). A main-frame one goes to ATL as "aborted <url>",
// where the WebView hands it to the app once (shouldOverrideUrlLoading, onPageStarted) as Android's would.
void nav_link(const S* url, bool main, const char* what) {
  if (!main)
    return;
  S sc = scheme_of(url);
  if (web_scheme(sc) || sc == "?" || sc == "javascript")
    return;
  logf("navigation %s: a %s: link, to the app", what, sc.c_str());
  emit("aborted %s", cs(url));
}
// when the last main-frame navigation to a web page started, 0 once it finished: a server redirect to an app link
// (read from the network log, below) counts only while one is pending, not a page's later requests
volatile int g_nav_pending_since = 0;  // seconds of CLOCK_MONOTONIC (+1, so 0 is none); one word, read by the network log thread
void h_nav_start(void*, const S* url, bool main) {
  if (main && web_scheme(scheme_of(url)))
    g_nav_pending_since = (int)(now_ms() / 1000) + 1;
  nav_link(url, main, "start");
}
void h_nav_finish(void*, const S* url, bool main) {
  if (main)
    g_nav_pending_since = 0;
  nav_link(url, main, "finish");
}

// ---------------------------------------------------------------- network log: server redirects to app links
// A server redirect to a scheme the engine cannot open (a sign-in page's 302 to myapp://callback?code=...) ends the
// main-frame navigation with no WebViewBase callback at all (webOS 10.3: DidStartNavigation for the page, then
// nothing; Chromium's own logs are compiled out). Chromium's network log names the target: the network service runs
// in this process, and the engine writes its net log (--log-net-log) into a FIFO that a thread here reads line by
// line, so nothing of it reaches the disk. A "Location:" response header with an app scheme while a main-frame
// navigation is pending (started under 60 s ago, not finished) goes to ATL as "aborted <url>"; ATL's WebView hands
// it to the app once. The log line names the scheme only (the URL carries a one-time sign-in code).
char g_netlog_path[600];

// the JSON string at p (after its opening quote) up to its closing quote, unescaped
S json_string(const char* p, const char* end) {
  S out;
  while (p < end && *p != '"') {
    if (*p != '\\' || p + 1 >= end) {
      out += *p++;
      continue;
    }
    char c = p[1];
    p += 2;
    if (c == 'u' && p + 4 <= end) {
      unsigned v = 0;
      if (sscanf(p, "%4x", &v) == 1) {
        if (v < 0x80) {
          out += (char)v;
        } else if (v < 0x800) {
          out += (char)(0xc0 | (v >> 6));
          out += (char)(0x80 | (v & 0x3f));
        } else {
          out += (char)(0xe0 | (v >> 12));
          out += (char)(0x80 | ((v >> 6) & 0x3f));
          out += (char)(0x80 | (v & 0x3f));
        }
      }
      p += 4;
    } else {
      out += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;  // \" \\ \/ and the rest as is
    }
  }
  return out;
}

void netlog_line(const char* l, size_t n) {
  const char* end = l + n;
  for (const char* p = l; p + 11 < end; ++p) {
    // a response header string of the event's "headers" array: "Location: <url>" (HTTP/2: "location: <url>")
    if (p[0] != '"' || (p[1] != 'L' && p[1] != 'l') || memcmp(p + 2, "ocation: ", 9) != 0)
      continue;
    S url = json_string(p + 11, end);
    S sc = scheme_of(&url);
    if (web_scheme(sc) || sc == "?" || sc == "javascript")
      continue;
    int since = g_nav_pending_since;
    if (!since || (int)(now_ms() / 1000) + 1 - since > 60) {
      logf("redirect to a %s: link outside a page navigation: left to the engine", sc.c_str());
      continue;
    }
    logf("redirect to a %s: link, to the app", sc.c_str());
    emit("aborted %s", url.c_str());
  }
}

void* netlog_reader(void* arg) {
  int fd = (int)(intptr_t)arg;
  static char buf[65536];
  S line;
  bool skip = false;  // a line over 1 MB (the log's first line, its constants): not looked at
  for (;;) {
    ssize_t r = read(fd, buf, sizeof buf);
    if (r < 0 && errno == EINTR)
      continue;
    if (r <= 0)
      break;
    const char* p = buf;
    const char* e = buf + r;
    while (p < e) {
      const char* nl = (const char*)memchr(p, '\n', e - p);
      size_t k = (nl ? nl : e) - p;
      if (!skip) {
        if (line.size() + k > (1u << 20)) {
          skip = true;
          line.clear();
        } else {
          line.append(p, k);
        }
      }
      if (!nl)
        break;
      if (!skip)
        netlog_line(line.data(), line.size());
      line.clear();
      skip = false;
      p = nl + 1;
    }
  }
  logf("network log reader ended");
  return nullptr;
}

// the FIFO and its reader, before the engine starts; false (no --log-net-log) if either fails
bool netlog_start() {
  snprintf(g_netlog_path, sizeof g_netlog_path, "%s/netlog.fifo", O.data);
  unlink(g_netlog_path);
  if (mkfifo(g_netlog_path, 0600) != 0) {
    logf("network log: no FIFO (%s): server redirects to app links stay in the engine", strerror(errno));
    return false;
  }
  // read and write end in one: the engine's open() does not wait for a reader, and the reader never sees EOF
  int fd = open(g_netlog_path, O_RDWR | O_CLOEXEC);
  if (fd < 0) {
    logf("network log: FIFO not opened (%s)", strerror(errno));
    unlink(g_netlog_path);
    return false;
  }
  pthread_t t;
  if (pthread_create(&t, nullptr, netlog_reader, (void*)(intptr_t)fd) != 0) {
    close(fd);
    unlink(g_netlog_path);
    return false;
  }
  pthread_detach(t);
  return true;
}
// LoadAborted: a navigation the engine dropped. A link to a scheme the engine has no handler for ends here, such as
// an app's sign-in redirect (myapp://callback?code=...): ATL's WebView hands it to the app as Android's would.
void h_aborted(void*, const S* url) {
  S sc = scheme_of(url);
  if (!web_scheme(sc))
    logf("load aborted: a %s: link, to the app", sc.c_str());
  emit("aborted %s", cs(url));
}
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
  const char* marker;  // an engine export only this version has (its check alone matches another's), or null
};
// webOS 10.3.x, Chrome 120.0.6099.270 (43UR7500PSC); from WAM's BlinkWebView (libWebAppMgr.so)
// One entry per webOS engine build, generated by genlayouts.py from vtdump.py outputs (WebAppMgr's BlinkWebView
// names the slots). "10.3.1" (= the 43UR7500's 10.3.2, Chrome 120) is tested on a TV; "11.2" (Chrome 132) comes from
// a user's report (engdump.py) and has a marker export, as its pure slots are 10.3's.
const Layout kLayouts[] = {
#include "layouts.inc"
};
const Layout* g_layout = nullptr;
void* g_vt[128];
void* g_wvt[64];

// ---------------------------------------------------------------- diagnostics: steps, crash report
// The last start-up step reached (in the crash report). Each step is logged the first time only (focus and show
// repeat); ATLCBE_CRASH_TEST=<text> crashes at the first step containing it, to test the report on a TV.
const char* volatile g_step = "start";
const char* g_seen_steps[64];
int g_nseen = 0;
void step(const char* s) {
  g_step = s;
  pthread_mutex_lock(&g_mu);
  bool seen = false;
  for (int i = 0; i < g_nseen && !seen; ++i)
    seen = g_seen_steps[i] == s;
  if (!seen && g_nseen < 64)
    g_seen_steps[g_nseen++] = s;
  pthread_mutex_unlock(&g_mu);
  if (seen)
    return;
  logf("step: %s", s);
  const char* t = getenv("ATLCBE_CRASH_TEST");
  if (t && *t && strstr(s, t)) {
    logf("ATLCBE_CRASH_TEST: crashing here");
    int* volatile bad = (int*)16;
    *bad = 1;
  }
}

// "libcbe.so+0x1234 in webos::WebViewBase::Foo()+0x10": a code address, by the dynamic loader's view (the exported
// symbol at or before it; a local function has no name and shows the nearest exported one before it)
void where(uintptr_t a, char* out, size_t n) {
  Dl_info di;
  const ElfW(Sym)* sym = nullptr;
  if (a < 4096 || !dladdr1((void*)a, &di, (void**)&sym, RTLD_DL_SYMENT) || !di.dli_fname) {
    snprintf(out, n, "0x%lx (in no library)", (unsigned long)a);
    return;
  }
  const char* lib = strrchr(di.dli_fname, '/');
  lib = lib ? lib + 1 : di.dli_fname;
  unsigned long off = (unsigned long)(a - (uintptr_t)di.dli_fbase);
  if (!di.dli_sname || !di.dli_saddr) {
    snprintf(out, n, "%s+0x%lx", lib, off);
    return;
  }
  unsigned long so = (unsigned long)(a - ((uintptr_t)di.dli_saddr & ~(uintptr_t)1));
  bool inside = sym && sym->st_size && so < sym->st_size;
  int st = -1;
  char* dn = abi::__cxa_demangle(di.dli_sname, nullptr, nullptr, &st);
  const char* nm = dn && st == 0 ? dn : di.dli_sname;
  if (inside)
    snprintf(out, n, "%s+0x%lx in %s+0x%lx", lib, off, nm, so);
  else
    snprintf(out, n, "%s+0x%lx (local function; nearest name before it: %s+0x%lx)", lib, off, nm, so);
  free(dn);
}

int g_crash_fd = 2;
const int kCrashSigs[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP};
struct sigaction g_prev[NSIG];
volatile sig_atomic_t g_crashing = 0;
char g_altstack[65536];
char g_maps[262144];
struct Map {
  uintptr_t lo, hi;
  bool x;
};
Map g_mapv[4096];
int g_nmap = 0;

const char* signame(int s) {
  switch (s) {
    case SIGSEGV: return "SEGV (bad memory access)";
    case SIGBUS: return "BUS (bad memory access)";
    case SIGILL: return "ILL (illegal instruction, also Chromium's CHECK)";
    case SIGFPE: return "FPE (arithmetic)";
    case SIGABRT: return "ABRT (abort)";
    case SIGTRAP: return "TRAP (Chromium's CHECK or a breakpoint)";
  }
  return "?";
}

// a crash report line: straight to the log's file descriptor (no stdio lock: the crash may hold it)
void cprintf(const char* fmt, ...) {
  char b[1200];
  int h = snprintf(b, sizeof b, g_role ? "atlcbe %7.0f ms [%s %d]: " : "atlcbe %7.0f ms: ", now_ms() - g_t0,
                   g_role ? g_role : "", (int)getpid());
  if (h < 0 || h >= (int)sizeof b)  // (without a role the format ignores the role and pid arguments)
    h = 0;
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(b + h, sizeof b - h - 1, fmt, ap);
  va_end(ap);
  if (n < 0)
    return;
  n += h;
  if (n > (int)sizeof b - 2)
    n = sizeof b - 2;
  b[n++] = '\n';
  ssize_t w = write(g_crash_fd, b, n);
  (void)w;
}

void read_maps() {
  int fd = open("/proc/self/maps", O_RDONLY);
  if (fd < 0)
    return;
  size_t len = 0;
  ssize_t r;
  while (len < sizeof g_maps - 1 && (r = read(fd, g_maps + len, sizeof g_maps - 1 - len)) > 0)
    len += r;
  close(fd);
  g_maps[len] = 0;
  g_nmap = 0;
  for (char* p = g_maps; *p && g_nmap < 4096;) {
    char* q;
    unsigned long lo = strtoul(p, &q, 16);
    if (*q == '-') {
      unsigned long hi = strtoul(q + 1, &q, 16);
      g_mapv[g_nmap++] = {lo, hi, q[0] == ' ' && q[3] == 'x'};
    }
    char* e = strchr(p, '\n');
    if (!e)
      break;
    p = e + 1;
  }
}

const Map* map_of(uintptr_t a) {
  for (int i = 0; i < g_nmap; ++i)
    if (g_mapv[i].lo <= a && a < g_mapv[i].hi)
      return &g_mapv[i];
  return nullptr;
}

void crash_handler(int sig, siginfo_t* si, void* ucv) {
  if (g_crashing++) {  // a second crash (in here or another thread): end with the signal
    signal(sig, SIG_DFL);
    if (si->si_code <= 0 || sig == SIGABRT)
      raise(sig);
    return;
  }
  int saved = errno;
  char tname[32] = "?";
  long tid = syscall(SYS_gettid);
  char p[64];
  snprintf(p, sizeof p, "/proc/self/task/%ld/comm", tid);
  int fd = open(p, O_RDONLY);
  if (fd >= 0) {
    ssize_t n = read(fd, tname, sizeof tname - 1);
    if (n > 0)
      tname[n - (tname[n - 1] == '\n')] = 0;
    close(fd);
  }
  cprintf("CRASH in the web engine: %s, sig %d code %d, address %p; %s process pid %d, thread %ld \"%s\"; "
          "last step: %s; layout %s",
          signame(sig), sig, si->si_code, si->si_addr, g_role ? g_role : "browser (helper)", (int)getpid(), tid,
          tname, g_step, g_layout ? g_layout->name : "-");
  uintptr_t pc = 0, lr = 0, sp = 0;
#if defined(__arm__)
  const mcontext_t& m = ((ucontext_t*)ucv)->uc_mcontext;
  pc = m.arm_pc;
  lr = m.arm_lr;
  sp = m.arm_sp;
  cprintf("  r0 %08lx r1 %08lx r2 %08lx r3 %08lx r4 %08lx r5 %08lx r6 %08lx r7 %08lx", m.arm_r0, m.arm_r1, m.arm_r2,
          m.arm_r3, m.arm_r4, m.arm_r5, m.arm_r6, m.arm_r7);
  cprintf("  r8 %08lx r9 %08lx r10 %08lx fp %08lx ip %08lx sp %08lx lr %08lx pc %08lx cpsr %08lx", m.arm_r8,
          m.arm_r9, m.arm_r10, m.arm_fp, m.arm_ip, m.arm_sp, m.arm_lr, m.arm_pc, m.arm_cpsr);
#else
  (void)ucv;
#endif
  // the names come from the dynamic loader and the demangler (malloc): should the crash hold one of their locks,
  // the alarm ends the process after 5 s (exit by SIGALRM instead of the crash signal; the lines above are written)
  alarm(5);
  char w[800];
  if (pc) {
    where(pc, w, sizeof w);
    cprintf("  pc %s", w);
    where(lr & ~(uintptr_t)1, w, sizeof w);
    cprintf("  lr %s", w);
  }
  read_maps();
  const Map* st = sp ? map_of(sp) : nullptr;
  if (st) {
    // the code addresses on the stack (return addresses, newest first; a few may be stale or data)
    uintptr_t end = st->hi < sp + 16384 ? st->hi : sp + 16384;
    int found = 0;
    // (the stack itself is executable on webOS 10.3: pointers into it are frame links, not code)
    for (uintptr_t a = sp & ~(uintptr_t)3; a + 4 <= end && found < 64; a += 4) {
      uintptr_t v = *(const uintptr_t*)a;
      const Map* mp = v > 4096 ? map_of(v) : nullptr;
      if (!mp || !mp->x || mp == st)
        continue;
      uintptr_t q = (v & ~(uintptr_t)1) - 1;  // inside the call instruction
      where(q, w, sizeof w);
      cprintf("  stack sp+0x%04lx: %08lx %s", (unsigned long)(a - sp), (unsigned long)v, w);
      ++found;
    }
    cprintf("  (%d code addresses on the stack)", found);
  }
  alarm(0);
  // the previous handler (the engine's own, or the default that ends the process) takes over
  sigaction(sig, &g_prev[sig], nullptr);
  if (!(g_prev[sig].sa_flags & SA_SIGINFO) && g_prev[sig].sa_handler == SIG_IGN)
    signal(sig, SIG_DFL);
  errno = saved;
  if (si->si_code <= 0 || sig == SIGABRT)
    raise(sig);  // sent (kill, raise, abort): send it again
  // a fault: returning runs the instruction again, now under the previous handler
}

void install_one(int s, bool save) {
  struct sigaction sa;
  memset(&sa, 0, sizeof sa);
  sa.sa_sigaction = crash_handler;
  sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
  sigemptyset(&sa.sa_mask);
  sigaction(s, &sa, save ? &g_prev[s] : nullptr);
}

// Chromium may set its own handlers during start-up: ours goes back in front and runs theirs after it
void* sig_watch(void*) {
  for (int i = 0;; ++i) {
    usleep(i < 600 ? 100000 : 2000000);
    for (int s : kCrashSigs) {
      struct sigaction cur;
      if (g_crashing || sigaction(s, nullptr, &cur))
        continue;
      void* h = (cur.sa_flags & SA_SIGINFO) ? (void*)cur.sa_sigaction : (void*)cur.sa_handler;
      if (h == (void*)crash_handler)
        continue;
      char w[400];
      if ((uintptr_t)h < 4096)
        snprintf(w, sizeof w, "%s", h == (void*)SIG_IGN ? "ignore" : "default");
      else
        where((uintptr_t)h, w, sizeof w);
      // (not "signal N": the report's likely causes read that as a crash)
      logf("the engine set its own handler for sig %d (%s): ours runs first again, then that one", s, w);
      g_prev[s] = cur;
      install_one(s, false);
    }
  }
  return nullptr;
}

void install_crash_report() {
  stack_t ss;
  memset(&ss, 0, sizeof ss);
  ss.ss_sp = g_altstack;
  ss.ss_size = sizeof g_altstack;
  sigaltstack(&ss, nullptr);  // this thread only: a stack overflow on the main thread can still be reported
  g_crash_fd = fileno(g_log);
  for (int s : kCrashSigs)
    install_one(s, true);
  pthread_t t;
  if (pthread_create(&t, nullptr, sig_watch, nullptr) == 0)
    pthread_detach(t);
}

// the engine's own vtable sizes (its symbol table) against the layout: a mismatch is a webOS version that needs
// its own layout (the report's webview-engine-layout.txt then has what genlayouts.py needs)
int vt_words(void* vt) {
  Dl_info di;
  const ElfW(Sym)* sym = nullptr;
  if (!vt || !dladdr1(vt, &di, (void**)&sym, RTLD_DL_SYMENT) || !sym)
    return -1;
  return (int)(sym->st_size / sizeof(void*));
}

void layout_check() {
  Dl_info di;
  memset(&di, 0, sizeof di);
  dladdr((void*)E.wvb_vtable, &di);
  struct stat st;
  memset(&st, 0, sizeof st);
  stat(di.dli_fname ? di.dli_fname : "/usr/lib/libcbe.so", &st);
  int wvb = vt_words(E.wvb_vtable), waw = vt_words(E.waw_vtable);
  int del = vt_words(dlsym(RTLD_DEFAULT, "_ZTVN5webos17WebOSMainDelegateE"));
  const char* ctor = E.wvb_ctor ? "(bool,int,int)"
                     : E.wvb_ctor_old ? "(int,int)"
                     : E.wvb_ctor_default ? "()" : "none";
  const char* init = E.wvb_init ? "6 args"
                     : E.wvb_init_mode ? "11 args (WebViewMode)"
                     : E.wvb_init_4x ? "9 args (iibb)" : "none";
  logf("engine %s (%lld bytes, mtime %lld, at %p): vtable words WebViewBase %d (layout %d), WebAppWindowBase %d "
       "(layout %d), WebOSMainDelegate %d; constructor %s, Initialize %s, WebOSMain %s",
       di.dli_fname ? di.dli_fname : "?", (long long)st.st_size, (long long)st.st_mtime, di.dli_fbase, wvb,
       g_layout->vt_words, waw, g_layout->win_words, del, ctor, init, E.wom_ctor ? "C++" : "C");
  if ((wvb > 0 && wvb != g_layout->vt_words) || (waw > 0 && waw != g_layout->win_words))
    logf("WARNING: this engine's vtables differ from layout %s: this webOS version needs its own layout",
         g_layout->name);
}

// the engine's layout: the base vtable's pure slots and the end of its primary group identify it
const Layout* detect() {
  void* pure = dlsym(RTLD_DEFAULT, "__cxa_pure_virtual");
  void** vt = E.wvb_vtable;
  for (const Layout& L : kLayouts) {
    if (L.marker && !dlsym(RTLD_DEFAULT, L.marker))
      continue;  // (layouts with a marker come first in the table)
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
  step("view: WebViewBase constructor");
  if (E.wvb_ctor)
    E.wvb_ctor(p, false, 1920, 1080);
  else if (E.wvb_ctor_old)
    E.wvb_ctor_old(p, 1920, 1080);
  else
    E.wvb_ctor_default(p);
  step("view: our handlers into its vtable");
  memcpy(g_vt, E.wvb_vtable, g_layout->vt_words * sizeof(void*));
  for (const Slot* s = g_layout->slots; s->index >= 0; ++s)
    g_vt[2 + s->index] = s->fn;
  *(void**)p = &g_vt[2];
  return p;
}

// Automatic window test (webOS 11.2, issue #10): 11.2 hides the ATL window ~1 s after this window (CARD, the app's
// id, in its surface group) joins it. On an engine with a marker layout (11.2), or with ATLCBE_AUTOTRY=1, each start
// takes the next setting below without a result in <data>/autotry.txt; once shown the helper adds
// "shown <n> <uptime>". The app's launcher (run.sh) reads the window helper's log when the app ends: hidden within
// 8 s -> "result <n> hidden" and the app starts again with the next one; on screen 15 s -> "result <n> ok", kept
// from then on. Explicit ATLCBE_WINDOW_TYPE / ATLCBE_WINDOW_APPID / ATLCBE_GROUP switch the test off.
struct WinTry {
  const char* name;
  const char* type;  // "" = not set
  bool appid, group;
};
const WinTry kWinTry[] = {
    {"overlay", "_WEBOS_WINDOW_TYPE_OVERLAY", true, true},
    {"popup", "_WEBOS_WINDOW_TYPE_POPUP", true, true},
    {"no window type", "", true, true},
    {"floating", "_WEBOS_WINDOW_TYPE_FLOATING", true, true},
    {"no app id", "_WEBOS_WINDOW_TYPE_CARD", false, true},
    {"no surface group", "_WEBOS_WINDOW_TYPE_CARD", true, false},
    {"overlay, no surface group", "_WEBOS_WINDOW_TYPE_OVERLAY", true, false},
    {"no window type, app id or surface group", "", false, false},
};
const int kWinTries = (int)(sizeof kWinTry / sizeof kWinTry[0]);
const WinTry* g_try = nullptr;
int g_try_n = -1;
bool g_try_kept = false;

void autotry_pick() {
  const char* force = getenv("ATLCBE_AUTOTRY");
  bool on = force && *force ? strcmp(force, "0") != 0 : (g_layout && g_layout->marker);
  if (!on || getenv("ATLCBE_WINDOW_TYPE") || getenv("ATLCBE_WINDOW_APPID") || getenv("ATLCBE_GROUP"))
    return;
  char p[640];
  snprintf(p, sizeof p, "%s/autotry.txt", O.data);
  int res[16] = {};  // 0 untried, 1 hidden, 2 ok
  FILE* f = fopen(p, "r");
  if (f) {
    char l[256], r[32];
    int n;
    while (fgets(l, sizeof l, f))
      if (sscanf(l, "result %d %31s", &n, r) == 2 && n >= 0 && n < kWinTries)
        res[n] = strcmp(r, "ok") ? 1 : 2;
    fclose(f);
  }
  for (int i = 0; i < kWinTries; ++i)
    if (res[i] == 2) {
      g_try_n = i, g_try = &kWinTry[i], g_try_kept = true;
      logf("window test: setting %d (%s) stayed on screen before: kept", i, g_try->name);
      return;
    }
  // webOS 11.2 (OLED77C5, issue #10: settings 1-4 hidden, "no app id" stayed on screen with the remote working):
  // without a result of this app's own and unless ATLCBE_AUTOTRY=1 asks for the test, the window has no app id
  if (!(force && *force)) {
    g_try_n = 4, g_try = &kWinTry[4], g_try_kept = true;
    logf("window: no app id (webOS 11.2 hides the app's window when this window has the app's id)");
    return;
  }
  for (int i = 0; i < kWinTries; ++i)
    if (!res[i]) {
      g_try_n = i, g_try = &kWinTry[i];
      logf("window test: trying setting %d of %d (%s)", i + 1, kWinTries, g_try->name);
      return;
    }
  logf("window test: every setting was hidden by webOS; the normal window again");
}

void autotry_shown() {
  if (!g_try || g_try_kept)
    return;
  char p[640], up[64] = "0";
  snprintf(p, sizeof p, "%s/autotry.txt", O.data);
  FILE* u = fopen("/proc/uptime", "r");
  if (u) {
    if (fscanf(u, "%63s", up) != 1)
      snprintf(up, sizeof up, "0");
    fclose(u);
  }
  FILE* f = fopen(p, "a");
  if (f) {
    fprintf(f, "shown %d %s %s\n", g_try_n, up, g_try->name);
    fclose(f);
  }
}

void* new_window() {
  void* w = calloc(1, 4096);
  step("window: WebAppWindowBase constructor");
  E.waw_ctor(w);
  memcpy(g_wvt, E.waw_vtable, g_layout->win_words * sizeof(void*));
  if (g_layout->win_ml_created >= 0)
    g_wvt[2 + g_layout->win_ml_created] = (void*)w_ml_created;
  if (g_layout->win_ml_will_destroy >= 0)
    g_wvt[2 + g_layout->win_ml_will_destroy] = (void*)w_ml_will_destroy;
  *(void**)w = &g_wvt[2];
  step("window: InitWindow");
  E.waw_init(w, 1920, 1080);
  step("window: SetWindowProperty");
  autotry_pick();
  // Test switches (an app's run/settings.conf ENV_ lines reach the helper through ATL): webOS 11.2 minimizes the
  // ATL window, and with it the group, ~1 s after this CARD window with the app's id joins the group (issue #10;
  // 10.3 stacks it). ATLCBE_WINDOW_TYPE=card|overlay|popup|floating|none (none: not set) or a full
  // _WEBOS_WINDOW_TYPE_* name; ATLCBE_WINDOW_APPID=<id>|none; ATLCBE_GROUP=0: no surface group (a window of its own).
  const char* wt = g_try ? (*g_try->type ? g_try->type : "none") : getenv("ATLCBE_WINDOW_TYPE");
  char wtype[96] = "_WEBOS_WINDOW_TYPE_CARD";
  if (wt && *wt) {
    if (!strncmp(wt, "_WEBOS_WINDOW_TYPE_", 19))
      snprintf(wtype, sizeof wtype, "%s", wt);
    else if (!strcmp(wt, "none"))
      wtype[0] = 0;
    else {
      snprintf(wtype, sizeof wtype, "_WEBOS_WINDOW_TYPE_%s", wt);
      for (char* c = wtype + 19; *c; ++c)
        *c = (char)toupper((unsigned char)*c);
    }
  }
  const char* wa = g_try ? (g_try->appid ? nullptr : "none") : getenv("ATLCBE_WINDOW_APPID");
  const char* wappid = wa && *wa ? (strcmp(wa, "none") ? wa : nullptr) : O.appid;
  if (g_try && !g_try->group)
    O.group = nullptr;
  logf("window: type %s, appId %s, group %s", wtype[0] ? wtype : "(not set)", wappid ? wappid : "(not set)",
       O.group ? O.group : "(none)");
  if (wtype[0])
    E.waw_prop(w, S("_WEBOS_WINDOW_TYPE"), S(wtype));
  if (wappid)
    E.waw_prop(w, S("appId"), S(wappid));
  E.waw_prop(w, S("_WEBOS_ACCESS_POLICY_KEYS_BACK"), S("true"));  // BACK goes to the page/app, not LSM
  // Chromium's window takes keys by its key mask, and the default mask has no HOME/BACK/EXIT (WAM sets BACK for
  // its apps the same way): without it BACK never reached the page (TV: neither keydown 461 nor the app's BACK)
  step("window: SetKeyMask");
  if (E.waw_key_mask)
    E.waw_key_mask(w, 2 /* webos::KEY_MASK_BACK */, true);
  if (O.group) {
    step("window: AttachToWindowGroup");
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
      step("window: AttachWebContents");
      E.waw_attach_wc(g_win, E.web_contents(g_view));
    }
    step("window: Show");
    E.waw_show(g_win);
    static bool told;
    if (!told) {
      told = true;
      autotry_shown();
    }
    step("view: SetVisible");
    E.visible(g_view, true);
    g_shown = true;
    if (!strcmp(line, "focus") || O.group) {
      step("window: FocusWindowGroupLayer, view: SetFocus");
      if (O.group && E.waw_focus_layer)
        E.waw_focus_layer(g_win);
      E.focus(g_view, true);
    }
    step("running (window shown)");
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
  } else if (!strcmp(line, "cookies")) {
    // cookies flush|clear: for ATL's CookieManager, which reads them from the engine's file. No cookie goes through
    // this port: any program on the TV can connect to it.
    void* p = E.profile ? E.profile() : nullptr;
    if (p && !strcmp(arg, "clear") && E.profile_remove)
      E.profile_remove(p, 1 << 2);  // REMOVE_COOKIES, in every engine version
    if (p && E.profile_flush)
      E.profile_flush(p);
    else
      logf("cookies: this engine has no call to store them");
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
    if (!hdr_end || len < want) {  // closed without a whole request (a browser's spare connection has none): no call
      close(c);
      continue;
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
  step("view: Initialize");
  if (E.wvb_init)
    E.wvb_init(g_view, S(O.appid), S(O.app_path), S("default"), S(""), S(""), false);
  else if (E.wvb_init_mode)
    E.wvb_init_mode(g_view, S(O.appid), S(O.app_path), S("default"), S(""), S(""), 1920, 1080, false, 0, false);
  else
    E.wvb_init_4x(g_view, S(O.appid), S(O.app_path), S("default"), S(""), S(""), 1920, 1080, false, false);
  step("view: SetViewportSize");
  E.viewport(g_view, 1920, 1080);
  step("view: SetBackgroundColor, SetAllowLocalResourceLoad, SetSpatialNavigationEnabled");
  if (E.bg) E.bg(g_view, 255, 255, 255, 0xFF);
  if (E.multi_windows)  // window.open and target=_blank load in this page, as in Android's WebView; a second view crashed
    E.multi_windows(g_view, false);
  if (E.local_res) E.local_res(g_view, true);
  if (E.spatial) E.spatial(g_view, true);
  logf("view ready (%s), bridge port %d", g_layout->name, O.bridge_port);
  if (O.url) {
    step("view: LoadUrl (first url)");
    E.load_url(g_view, S(O.url));
  }
  pthread_t t;
  pthread_create(&t, nullptr, client_thread, nullptr);
  step("running (view ready, waiting for ATL's commands)");
  return 0;
}

// LG's WebOSMainDelegate has one virtual (AboutToCreateContentBrowserClient) on every webOS checked: the engine calls
// it once its UI loop runs, and we make the view then. Spare slots log a call, so an engine with more virtuals
// (another webOS version) shows which one it calls instead of jumping to whatever follows the table.
bool g_view_scheduled = false;
template <int N>
void* d_slot(void*) {
  logf("engine called WebOSMainDelegate slot %d%s", N, N ? " (10.3 has only slot 0)" : "");
  if (!g_view_scheduled && !g_role) {
    g_view_scheduled = true;
    E.g_timeout_add(50, create_view, nullptr);
  }
  return nullptr;
}
void* g_dvt[2 + 8] = {nullptr, nullptr, (void*)d_slot<0>, (void*)d_slot<1>, (void*)d_slot<2>, (void*)d_slot<3>,
                      (void*)d_slot<4>, (void*)d_slot<5>, (void*)d_slot<6>, (void*)d_slot<7>};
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
    // glibc's fatal messages (double free, stack smashing) go to the terminal otherwise: none here, so to cbe.log
    setenv("LIBC_FATAL_STDERR_", "1", 1);
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    exe[n > 0 ? n : 0] = 0;
    execv(exe, argv);
    fprintf(stderr, "atlcbe: re-exec %s: %s\n", exe, strerror(errno));
    return 127;
  }
  static char wom[256];
  static char role[32];
  for (int i = 1; i < argc; ++i)
    if (!strncmp(argv[i], "--type=", 7)) {
      snprintf(role, sizeof role, "%s", argv[i] + 7);
      g_role = role;
    }
  if (g_role) {  // engine subprocess (renderer, utility): the helper's log (ATLCBE_LOG), else stderr (cbe.log)
    const char* lp = getenv("ATLCBE_LOG");
    FILE* f = lp && *lp ? fopen(lp, "a") : nullptr;
    if (f)
      g_log = f;
    install_crash_report();
    logf("engine subprocess started");
    if (!load_engine())
      return 3;
    step("subprocess: WebOSMain::Run");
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
  setenv("ATLCBE_LOG", logp, 1);  // the engine's subprocesses log here too
  {
    char when[64] = "?";
    time_t t = time(nullptr);
    struct tm tm;
    if (localtime_r(&t, &tm))
      strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &tm);
    logf("---- helper start %s, pid %d", when, (int)getpid());
    fprintf(stderr, "---- atlcbe helper start %s, pid %d ----\n", when, (int)getpid());  // cbe.log: the engine's
    fflush(stderr);
  }
  install_crash_report();
  step("engine: looking up its functions");
  if (!load_engine())
    return 3;
  step("engine: matching its layout");
  g_layout = detect();
  if (!g_layout)
    return 4;
  const char* gsw = getenv("ATLCBE_GROUP");  // test switch (see new_window): 0 = no surface group
  if (gsw && !strcmp(gsw, "0"))
    O.group = nullptr;
  logf("engine layout %s, socket %s, group %s", g_layout->name, O.sock ? O.sock : "-", O.group ? O.group : "-");
  layout_check();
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
                      "--enable-features=NetworkServiceInProcess2", "--user-agent-suffix=SmartTV",
                      // no passkeys and no Bluetooth, as in Android's WebView: LG's engine offers both to pages, but
                      // credentials.get({publicKey}) and bluetooth.getAvailability() are never answered, and Google's
                      // sign-in page waits for the answer
                      "--disable-blink-features=WebAuth,WebBluetooth"};
  for (const char* s : sw)
    args[na++] = s;
  static char a_nl[640];
  if (netlog_start()) {  // server redirects to app links (see netlog_line)
    snprintf(a_nl, sizeof a_nl, "--log-net-log=%s", g_netlog_path);
    args[na++] = a_nl;
  }
  const char* verbose = getenv("ATLCBE_DEBUG");
  if (verbose && *verbose && *verbose != '0') {  // Extra logging: Chromium's info logs too (cbe.log)
    args[na++] = "--enable-logging=stderr";
    args[na++] = "--log-level=0";
    logf("verbose: Chromium logs at info level");
  }
  args[na] = nullptr;
  setenv("EGL_PLATFORM", "wayland", 1);
  setenv("XDG_RUNTIME_DIR", "/tmp/xdg", 0);
  int rc;
  if (E.wom_ctor && E.wom_run) {
    step("engine: WebOSMain constructor");
    E.wom_ctor(wom, &g_delegate);
    step("engine: WebOSMain::Run (Chromium starts, then calls the delegate)");
    rc = E.wom_run(wom, na, args);
  } else {
    // webOS 4.x: plain C WebOSMain, no delegate; the view is made once the engine's glib UI loop runs (untested)
    E.g_timeout_add(500, create_view, nullptr);
    step("engine: WebOSMain (C, webOS 4.x)");
    rc = E.wom_c(na, args);
  }
  logf("engine ended (%d)", rc);
  return rc;
}
