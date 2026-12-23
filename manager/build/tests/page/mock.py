# mock.py: serves the manager page (CSS/PAGE from nrmgr.py) with fake /api/state and /api/summary for a browser test
import json, sys, http.server, runpy
from pathlib import Path
sys.path.insert(0, str(Path(sys.argv[1]).resolve().parent))
vals = runpy.run_path(sys.argv[1])
HTML = vals["PAGE"] % {"css": vals["CSS"]}
STATE = {"auth": True, "status": "idle", "busy": "", "legacy": [],
         "storage": {"internal_free_mb": 221, "drives": [], "apps": [], "jail": {"ok": True}, "atl_drive": ""},
         "apps": [{"id": "io.github.sarahahzub.webosatl.app.comvixizoomi", "title": "Zoomi", "pkg": "com.vixi.zoomi",
                   "mb": 9, "ver": "1", "leanback": True, "dpad": "keys", "cursor": False, "hw": True,
                   "usb": [False, False], "usb_cache_bad": False, "xl": False, "xl_once": False}]}
POSTS = []
CODES = {"1234567": "https://example.com/app.apk", "28": "https://example.com/list?a=1&b=<b>"}
SUMMARY = "ATL WebOS 0.2.107 summary\napp: Zoomi (com.vixi.zoomi)\nlast run: exit 0 after 41 s\nline with <tags> & quotes \"x\"\n"
class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def out(self, code, body, ctype):
        b = body.encode()
        self.send_response(code); self.send_header("Content-Type", ctype); self.send_header("Content-Length", str(len(b)))
        self.end_headers(); self.wfile.write(b)
    def do_GET(self):
        p = self.path.split("?")[0]
        if p == "/": self.out(200, HTML, "text/html; charset=utf-8")
        elif p == "/api/state": self.out(200, json.dumps(STATE), "application/json")
        elif p == "/api/summary": self.out(200, SUMMARY, "text/plain; charset=utf-8")
        else: self.out(404, "", "text/plain")
    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length") or 0)).decode("latin-1")
        POSTS.append((self.path, body))
        if self.path.startswith("/api/upload"):
            self.out(200, json.dumps({"ok": True, "msg": "installed (mock)"}), "application/json")
        elif self.path == "/api/code":
            code = json.loads(body)["code"]
            self.out(200, json.dumps({"ok": True, "msg": "", "url": CODES[code]} if code in CODES else
                                     {"ok": False, "msg": "Code %s does not exist (mock)" % code}), "application/json")
        elif self.path == "/api/url":
            page = not json.loads(body)["url"].endswith(".apk")
            self.out(200, json.dumps({"ok": False, "msg": "a web page (mock)", "page": True} if page else
                                     {"ok": True, "msg": "installed (mock)"}), "application/json")
        elif self.path == "/api/settings":
            self.out(200, json.dumps({"ok": True, "msg": "saved: applies the next time the app starts"}), "application/json")
        elif self.path == "/api/extra":
            on = json.loads(body).get("on", True)
            STATE["apps"][0]["xl"] = bool(on)
            self.out(200, json.dumps({"ok": True, "msg": "extra logging %s (mock)" % ("on" if on else "off")}), "application/json")
        elif self.path == "/api/posts":
            self.out(200, json.dumps(POSTS), "application/json")
        else:
            self.out(404, "{}", "application/json")
http.server.ThreadingHTTPServer(("127.0.0.1", 8765), H).serve_forever()
