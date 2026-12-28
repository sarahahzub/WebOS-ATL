"""atlweb.py: Android WebViews on webOS 3.

LG's web engine library is too old there for native/atlcbe. A small hidden web app (WEB_ID, made here, installed by the
manager on webOS 3 only) shows the pages in the TV's own WebAppMgr instead, and this helper connects it to ATL: it
speaks atlcbe's control protocol with android.webkit.CbeEngine (a loopback port in control.port; commands load, js,
addscript, bg, show, hide, back, reload, ret; events started, finished, failed, aborted, title, progress, history,
backtop, call, gone) and WebSocket with the page (web/page.js).

  webhelper --atlcbe=tcp --data=<dir> --appid=<the Android app's webOS id>   (started by ATL at the first WebView)

How a page is opened, so that the app's scripts are in it before its own:
  - http(s): the web app goes to /robots.txt of the site, page.js reads the page from there, sets its address and
    writes it with our part in front. A page that cannot be read that way (not HTML, a redirect to another site) is
    opened as it is; the app's scripts then come after the page's own.
  - the app's own files (assets, loadData): from the server here, with our part in front.
A page is hidden until its WebView is on screen and it has something to show: then the web app comes to the front
(webOS 3 cannot put it into the app's window). With the WebView gone the app's window comes back. XDGSHIM_HOLD tells
xdgshim both: the app stays open under its page, and asks webOS for its place in front again. The app itself is never
launched for that: webOS 3 ends and restarts a native app that does not register with it. A WebView with a transparent
background stays hidden: it is a layer over the app's own picture, such as a video.
webOS stops a page 0.25 s after it left the screen (enableBackgroundRun counts only for overlay windows), but not one that
never was there: so for the next page the web app starts anew then.
"""
import base64
import binascii
import hashlib
import io
import itertools
import json
import mimetypes
import os
import random
import re
import secrets
import signal
import socket
import struct
import subprocess
import sys
import tarfile
import threading
import time
import urllib.parse

HERE = os.path.dirname(os.path.abspath(__file__))
WEB_ID = "io.github.sarahahzub.webosatl.app.web"
VERSION = "1.0.1"                           # a change of web/ or of web_ipk needs a new one: TVs that have it install it again
SAM = "luna://com.webos.applicationManager/"
WEB_SCHEMES = ("http", "https", "file", "data", "about", "blob", "javascript", "chrome")
DOCTYPE = re.compile(rb"(?is)^((?:\s|\xef\xbb\xbf|<!--.*?-->)*(?:<!doctype[^>]*>)?)")
START_SECONDS, BLANK_SECONDS, PAGE_SECONDS, ANSWER_SECONDS = 12, 8, 25, 5
FRONT_SECONDS, RAISE_SECONDS, LOST_SECONDS = 10, 3, 4
ERROR_PAGE = re.compile(r"(?i)data:text/html,chromewebdata|chrome-error:|file:.*/loaderror\.html")  # the browser's, WebAppMgr's
HISTORY = 50                                # entries the browser keeps
ANY_SITE = "Access-Control-Allow-Origin: *\r\nAccess-Control-Allow-Headers: *\r\nAccess-Control-Allow-Private-Network: true\r\n"
SHOWS = ("direct", "open", "done", "")      # stages in which the web app has something to show ("": an error)


# ------------------------------------------------------------------ the web app
def _web(name):
    with open(os.path.join(HERE, "web", name), encoding="utf-8") as f:
        return f.read()


def page_script(port, token):
    base = "127.0.0.1:%d/%s/" % (port, token)
    return (_web("page.js").replace("@WS@", "ws://" + base + "ws").replace("@HTTP@", "http://" + base)
            .replace("@START@", "/%s/index.html" % WEB_ID))


def web_ipk(icon):
    """the web app's IPK: its files name this TV's port and key, which only the helper and the app know"""
    port, token = random.SystemRandom().randrange(20000, 32000), secrets.token_hex(16)
    info = {"id": WEB_ID, "version": VERSION, "vendor": "ATL WebOS", "type": "web", "main": "index.html",
            "title": "ATL web pages", "icon": "icon.png", "largeIcon": "icon.png", "visible": False,
            "noSplashOnLaunch": True, "enableBackgroundRun": True, "disableBackHistoryAPI": True,
            "handlesRelaunch": False,       # so that each launch brings it to the front, not only the first
            "trustLevel": "netcast",
            "vendorExtension": {"allowCrossDomain": False}}  # True lets each page read all other sites, with their cookies
    script = page_script(port, token).encode()
    base = "./usr/palm/applications/" + WEB_ID
    files = [("./usr", None), ("./usr/palm", None), ("./usr/palm/applications", None), (base, None),
             (base + "/appinfo.json", json.dumps(info, indent=1).encode()), (base + "/icon.png", icon),
             (base + "/index.html", _web("index.html").encode()), (base + "/page.js", script),
             (base + "/helper.json", json.dumps({"port": port, "token": token}).encode()),
             (base + "/webOSUserScripts", None), (base + "/webOSUserScripts/userScript.js", script)]
    control = ("Package: %s\nVersion: %s\nSection: misc\nPriority: optional\nArchitecture: all\nInstalled-Size: 32\n"
               "Maintainer: ATL WebOS\nDescription: web pages of ATL WebOS apps\nwebOS-Package-Format-Version: 2\n"
               "webOS-Packager-Version: x.y.x\n" % (WEB_ID, VERSION)).encode()

    def targz(items):
        b = io.BytesIO()
        with tarfile.open(fileobj=b, mode="w:gz", format=tarfile.USTAR_FORMAT) as tf:
            for path, data in items:
                t = tarfile.TarInfo(path)
                t.type, t.mode, t.mtime = tarfile.DIRTYPE if data is None else tarfile.REGTYPE, 0o755 if data is None else 0o644, int(time.time())
                t.size = len(data or b"")
                tf.addfile(t, io.BytesIO(data or b""))
        return b.getvalue()
    out = b"!<arch>\n"
    for n, c in (("debian-binary", b"2.0\n"), ("control.tar.gz", targz([("./control", control)])), ("data.tar.gz", targz(files))):
        out += ("%-16s%-12d%-6d%-6d%-8s%-10d`\n" % (n, time.time(), 0, 0, "100644", len(c))).encode() + c + (b"\n" if len(c) % 2 else b"")
    return out


# ------------------------------------------------------------------ small parts
def scheme(url):
    m = re.match(r"\s*([A-Za-z][A-Za-z0-9+.-]*):", url or "")
    return m.group(1).lower() if m else ""


SITE = re.compile(r"(?i)^\s*(https?://[^/?#]+)")
SMALL = re.compile(r"/(robots\.txt\?atl=\d+|atl-\d+\.html)$")  # what we open first (Helper.go)


def origin(url):
    m = SITE.match(url or "")
    return m.group(1).lower() if m else ""


def with_script(html, script):
    """our part goes behind the doctype: in front of it the page would be laid out as one without"""
    m = DOCTYPE.match(html)
    return html[:m.end()] + b"<script>" + script.replace(b"</", b"<\\/") + b"</script>" + html[m.end():]


class Page:
    """the WebSocket of the page that is open now"""
    def __init__(self, conn):
        self.conn, self.lock = conn, threading.Lock()

    def send(self, **o):
        d = json.dumps(o).encode()
        n = len(d)
        h = bytes([0x81, n]) if n < 126 else b"\x81\x7e" + struct.pack(">H", n) if n < 65536 else b"\x81\x7f" + struct.pack(">Q", n)
        try:
            with self.lock:
                self.conn.sendall(h + d)
        except OSError:
            pass

    def messages(self, rest):
        """the texts the page sends, until it is gone"""
        f, text = self.conn.makefile("rb"), b""
        buf = io.BytesIO(rest)

        def read(n):
            d = buf.read(n)
            while len(d) < n:
                more = f.read(n - len(d))
                if not more:
                    raise EOFError
                d += more
            return d
        try:
            while True:
                a, b = read(2)
                n = b & 127
                n = struct.unpack(">H", read(2))[0] if n == 126 else struct.unpack(">Q", read(8))[0] if n == 127 else n
                if n > 64 << 20:
                    return
                mask, d = read(4), read(n)
                if a & 15 == 8:
                    return
                if a & 15 not in (0, 1):
                    continue
                key = (mask * (n // 4 + 1))[:n]
                text += (int.from_bytes(d, "big") ^ int.from_bytes(key, "big")).to_bytes(n, "big")
                if a & 128:
                    yield json.loads(text.decode("utf-8", "replace"))
                    text = b""
        except (OSError, EOFError, ValueError):
            return


# ------------------------------------------------------------------ the helper
class Helper:
    def __init__(self, data, appid, port, token):
        self.data, self.appid, self.port, self.token = data, appid, port, token
        self.base = "http://127.0.0.1:%d/%s/" % (port, token)
        self.lock = threading.RLock()       # the state below
        self.out_lock = threading.Lock()    # the control connection
        self.client = None                  # ATL
        self.page = None                    # the page that is connected now
        self.nav, self.url, self.stage, self.until = 0, "", "", 0
        self.html, self.kind = b"", ""      # the page of a data: or about: address
        self.here = ""                      # the address in the browser
        self.scripts, self.queue = [], []   # addscript; js waiting for the page
        self.index, self.first = 0, 1       # where we are in the browser's history, and ATL's first page there
        self.entries = 0                    # how long that history is
        self.how = ""                       # what we asked for: "back", "same" (no new entry), "new"
        self.transparent = self.on = False  # the WebView: is it only a layer, is it on screen
        self.small = False                  # a small error page was looked for
        self.again = False                  # the web app was started a second time
        self.late = False                   # small files get no user script on this TV
        self.lost = 0                       # since when no page is connected; one with a strict policy never is
        self.shut = False                   # the page that is there is such a one: only a restart gets us a new one
        self.asking = False                 # is the web app still there? (alive)
        self.front = ""                     # "": hidden, "wanted" (nothing to show yet), "opening", "shown"
        self.front_until = 0                # when we stop waiting for the page to be on screen
        self.hidden = True                  # what the page says
        self.seen = False                   # the page was on screen since the web app started
        self.raise_until = 0                # the app's window is asked back until then
        self.launches, self.launched = [], threading.Condition()
        threading.Thread(target=self.launcher, daemon=True).start()
        self.answers, self.calls = {}, itertools.count(1)
        self.answered = threading.Condition()
        self.hold = os.path.join(data, "front")
        self.drop_hold()

    def log(self, text):
        print("atlweb %.2f %s" % (time.monotonic(), text), flush=True)

    # -------------------------------------------------------------- ATL
    def emit(self, line):
        try:
            with self.out_lock:
                if self.client:
                    self.client.sendall((line.replace("\r", " ").replace("\n", " ") + "\n").encode("utf-8", "replace"))
        except OSError:
            pass

    def control(self):
        s = socket.socket()
        s.bind(("127.0.0.1", 0))
        s.listen(2)
        p = os.path.join(self.data, "control.port")
        with open(p + ".tmp", "w") as f:
            f.write("%d\n" % s.getsockname()[1])
        os.rename(p + ".tmp", p)
        c, _ = s.accept()
        c.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.client = c
        self.emit("ready")
        for line in c.makefile("r", encoding="utf-8", errors="replace", newline="\n"):
            cmd, _sep, arg = line.rstrip("\n").partition(" ")
            if cmd == "ret":
                n, _sep, value = arg.partition(" ")
                with self.answered:
                    if n in self.answers:   # a page waits for it (call)
                        self.answers[n] = value
                        self.answered.notify_all()
                continue
            if cmd != "js":
                self.log("cmd %s %s" % (cmd, arg[:200] if cmd in ("bg",) else origin(arg) or scheme(arg)))
            with self.lock:
                f = getattr(self, "do_" + cmd, None)
                if f:
                    f(arg)
        self.log("ATL is gone")

    def do_load(self, url):
        self.nav += 1
        self.url, self.html, self.kind = url, b"", "text/html"
        self.drop_queue()
        s = scheme(url)
        if s and s not in WEB_SCHEMES:
            self.emit("aborted " + url)
            return
        self.emit("started")
        if self.page and not self.stopped():
            self.go()
        elif self.page or self.shut:
            self.restart()
        else:
            self.start()

    def start(self):
        """in the background: with preload, webOS leaves a web app that runs already as it is"""
        self.seen = False
        self.step("starting", START_SECONDS)
        self.launch({"id": WEB_ID, "preload": "full", "keepAlive": True})

    def stopped(self):
        """webOS runs nothing in a page that was on screen and is not now"""
        return self.seen and self.front not in ("opening", "shown")

    def do_js(self, js):
        if self.page and self.stage in ("open", "done") and not self.stopped():
            self.page.send(cmd="js", js=js)
            return
        self.queue.append(js)
        if not self.stage or self.shut:     # nobody there to run it
            self.drop_queue()

    def do_addscript(self, js):
        self.scripts.append(js)
        if self.page and self.stage in ("open", "done"):
            self.page.send(cmd="addscript", js=js)

    def do_bg(self, argb):
        try:
            self.transparent = int(argb, 16) >> 24 == 0
        except ValueError:
            return
        if self.on:
            self.show_or_hide()

    def do_back(self, _arg):
        if self.page and self.index > self.first:
            self.how = "back"
            self.page.send(cmd="back")

    def do_reload(self, _arg):
        if self.page:
            self.how = "same"
            self.page.send(cmd="reload")

    def do_show(self, _arg):
        self.on = True
        self.show_or_hide()

    def do_hide(self, _arg):
        self.on = False
        self.show_or_hide()

    def show_or_hide(self):
        if not self.on or self.transparent:
            if self.on:
                self.log("transparent page: it stays hidden")
            was, self.front = self.front, ""
            if was in ("opening", "shown"):
                self.app_back()
        elif not self.front:
            stopped, self.front = self.stopped(), "wanted"
            if self.nav and (self.stage in SHOWS or stopped):
                self.to_front()

    def to_front(self):
        self.log("the page comes to the front")
        self.front, self.front_until = "opening", time.monotonic() + FRONT_SECONDS
        self.write_hold("hold")
        self.launch({"id": WEB_ID})

    def app_back(self):
        self.log("the app comes back to the front")
        self.write_hold("raise")
        self.raise_until = time.monotonic() + RAISE_SECONDS

    def write_hold(self, text):
        """for xdgshim: "hold", the app's window is behind its page, not left; "raise", it is wanted back"""
        self.raise_until = 0
        with open(self.hold, "w") as f:
            f.write(text + "\n")

    def drop_hold(self):
        self.raise_until = 0
        try:
            os.remove(self.hold)
        except OSError:
            pass

    def drop_queue(self):
        """scripts whose page never came: evaluateJavascript's callback gets its answer"""
        for js in self.queue:
            m = re.search(r"atlBridge\.call\('__jsr',\{i:(\d+),v:r\}\)", js[-120:])
            if m:
                self.emit('call %d __jsr {"i":%s,"v":null}' % (next(self.calls), m.group(1)))
        self.queue = []

    # -------------------------------------------------------------- opening a page
    def step(self, stage, secs):
        self.stage, self.until = stage, time.monotonic() + secs if secs else 0
        if self.front == "wanted" and stage in SHOWS:
            self.to_front()

    def moved(self, by):
        self.index += by
        if self.index >= HISTORY:           # the browser drops the oldest
            self.first = max(0, self.first - (self.index - HISTORY + 1))
            self.index = HISTORY - 1

    def came(self, m):
        """a page is there: is it a new entry in the history?"""
        how, self.how = self.how, ""
        n, was = m.get("n", 1), self.entries
        self.entries = n
        if not how and m.get("how") == 2 and m.get("href") == self.here:
            return                          # back from a page that was never connected
        if how == "back" or not how and m.get("how") == 2:
            self.moved(-1)
        elif how == "same" or not how and m.get("how") == 1:
            pass
        elif self.index == HISTORY - 1:
            self.moved(1)
        elif n != was or n == self.index + 2:
            self.index = n - 1
        else:                               # in the place of the last one, which was still loading
            self.first = min(self.first, self.index)

    def visit(self, url, replace=False):
        replace = replace or bool(SMALL.search(self.here))  # the last page never came
        self.how = "same" if replace else "new"
        self.page.send(cmd="go", url=url, replace=replace)

    def go(self):
        """the web app is there: to the page, or to the small file of its site first"""
        s, own = scheme(self.url), "file://" + self.data + "/"
        if s in ("http", "https") and self.late:
            self.direct("as before", False)
            return
        if s in ("http", "https"):
            self.small = False
            self.step("blank", BLANK_SECONDS)
            self.visit("%s/robots.txt?atl=%d" % (SITE.match(self.url).group(1), self.nav))
            return
        self.step("page", PAGE_SECONDS)
        if self.url.startswith(own):
            path, sep, rest = self.url[len(own):].partition("#")
            path, q, query = path.partition("?")
            self.visit("%sf/%s?%s%s%s" % (self.base, urllib.parse.quote(urllib.parse.unquote(path)), query + "&" if q else "", "atl=%d" % self.nav, sep + rest))
            return
        if s == "data":
            head, _sep, body = self.url[5:].partition(",")
            self.kind = head.partition(";")[0].strip().lower() or "text/plain"
            body = urllib.parse.unquote_to_bytes(body)
            try:
                self.html = base64.b64decode(body) if head.lower().endswith(";base64") else body
            except (binascii.Error, ValueError):
                self.html = body
        self.visit("%sd/%d" % (self.base, self.nav))

    def direct(self, why, replace=True):
        self.log("opened as it is (%s): the app's scripts come after the page's own" % why)
        self.step("direct", PAGE_SECONDS)
        if self.page:
            self.visit(self.url, replace)

    def app_url(self, url):
        """a page's address as ATL knows it"""
        if url.startswith(self.base + "f/"):
            return "file://%s/%s" % (self.data, re.sub(r"[?&]atl=\d+", "", urllib.parse.unquote(url[len(self.base) + 2:])))
        return self.url if url.startswith(self.base) else url

    def on_hello(self, page, m):
        self.page, self.lost, self.shut = page, 0, False
        href, home = m.get("href", ""), m.get("home")
        if home and m.get("how") == 2:      # one back from the first page
            self.index = self.first - 1
        elif home or not self.nav:          # the start page, or what an earlier app left there
            self.entries = m.get("n", 1)
            self.index = self.entries - 1
            self.first = self.index + 1
        elif href.startswith(self.base + "link?"):
            page.send(cmd="back")
            return
        else:
            self.came(m)
        self.here = href
        if self.stage == "starting":
            self.log("the web app is up")
            self.go()
            if not self.nav > 1:
                threading.Thread(target=self.inspector, daemon=True).start()
        elif not self.nav or m.get("nav"):  # nothing wanted yet; or our part was in the page from the start
            pass
        elif home and m.get("how") == 2:
            self.emit("history 0")
            self.emit("backtop")
        elif home:
            self.log("the web app began again")
            self.go()
        elif ERROR_PAGE.match(href):
            self.failed()
        elif self.stage == "blank":
            here = origin(href)
            if here not in (origin(self.url), origin(self.url).replace("http:", "https:", 1)):
                self.direct("the site leads elsewhere")
            elif self.front and not self.small and m.get("type") != "text/html":
                self.small, self.how = True, "same"
                page.send(cmd="small", url="%s/atl-%d.html" % (here, self.nav))
            else:
                self.fetch(here)
        else:
            if self.stage != "direct" and not href.startswith(self.base):  # by itself: a link, a form, a redirect
                self.nav += 1
                self.url = href
                self.emit("started")
            self.step("open", PAGE_SECONDS)
            page.send(cmd="late", nav=self.nav, scripts=self.scripts)

    def fetch(self, site):
        self.step("page", PAGE_SECONDS)
        self.page.send(cmd="fetch", nav=self.nav, url=SITE.sub(lambda _m: site, self.url, count=1), scripts=self.scripts)

    def failed(self):
        self.log("could not be opened")
        self.drop_queue()
        self.step("", 0)
        self.emit("failed -2 " + self.url)

    def on_message(self, page, m):
        ev = m.get("ev")
        if ev == "hello":
            self.on_visible(m.get("hidden"))
            self.on_hello(page, m)
            return
        if page is not self.page:
            return
        if ev == "direct":
            self.direct(m.get("why"))
        elif ev == "stay" and self.stage == "blank":
            self.how = ""
            self.fetch(origin(self.url))
        elif ev in ("begin", "late", "dom"):
            if ev == "begin":
                self.here = m.get("href", "")
                self.step("open", PAGE_SECONDS)
            else:
                self.flush()
        elif ev == "loaded":
            self.here = m.get("href", "")
            self.flush()
            self.emit("history %d" % (self.index > self.first))  # an app may ask in its onPageFinished
            self.finished(self.app_url(m.get("href", "")))
        elif ev == "moved":                 # within the page: pushState, an #anchor, or back over one
            if self.how == "back" or not m.get("push") and m.get("n") != self.index + 2 and self.index < HISTORY - 1:
                self.moved(-1)
            else:
                self.moved(m.get("push") or 1)
            self.how, self.here, self.entries = "", m.get("href", ""), m.get("n", 1)
            self.emit("history %d" % (self.index > self.first))
        elif ev == "title":
            self.emit("title " + m.get("title", ""))
        elif ev == "link":
            self.log("a %s: link, to the app" % scheme(m.get("url")))
            self.emit("aborted " + m.get("url", ""))
        elif ev == "back":
            self.emit("backtop")
        elif ev == "close":
            self.do_back("")
        elif ev == "call":
            self.emit("call %d %s %s" % (next(self.calls), m.get("name"), m.get("arg")))
        elif ev == "visible":
            self.on_visible(m.get("hidden"))

    def on_visible(self, hidden):
        self.hidden = bool(hidden)
        self.seen = self.seen or not hidden
        if not hidden and self.front in ("opening", "shown"):
            self.front = "shown"
            self.write_hold("hold")
            if self.stage in ("open", "done"):
                self.flush()                # what came while it was stopped
        elif not hidden:                    # it came late, or from the list of open apps
            self.app_back()
        elif self.front == "shown":         # Home or another app, not us
            self.log("the page was left")
            self.front = ""
            self.drop_hold()
        elif self.raise_until:              # the app's window is back
            self.drop_hold()

    def flush(self):
        if self.stopped():
            return
        q, self.queue = self.queue, []
        for js in q:
            self.page.send(cmd="js", js=js)

    def finished(self, url):
        self.step("done", 0)
        self.again = False
        self.emit("progress 1.00")
        self.emit("finished " + url)

    def watch(self):
        """what never came, and what is over"""
        while True:
            time.sleep(0.5)
            with self.lock:
                now = time.monotonic()
                if self.raise_until and now > self.raise_until:
                    self.drop_hold()
                if self.front == "opening" and self.page and self.front_until and now > self.front_until:
                    self.front_until = 0
                    if self.hidden and self.seen and not self.again:
                        self.log("the page does not come back: opened anew")
                        self.again = True
                        self.restart()
                    elif self.hidden:       # it may still come (on_visible), but Home is Home again
                        self.log("the page is not on screen")
                        self.drop_hold()
                    else:                   # it was there all the time
                        self.front = "shown"
                if self.lost and now > self.lost + LOST_SECONDS and self.stage in ("open", "done"):
                    self.no_page(now)
                if self.until and now > self.until:
                    self.until = 0
                    self.nothing_came()

    def nothing_came(self):
        self.log("nothing came: " + self.stage)
        if self.page and self.stopped() and self.stage in ("blank", "page", "direct"):  # hidden while it was loading
            self.restart()
        elif self.stage == "starting" and not self.again:  # up, with a page that does not let us in
            self.again = True
            self.restart()
        elif self.stage == "starting":
            self.failed()
            self.emit("gone")
            self.stop()
        elif self.stage == "blank":
            self.late = True
            self.direct("no small file")
        elif self.stage == "open":          # something in it still loads
            self.flush()
            self.finished(self.url)
        elif self.stage == "direct" and not self.page:  # it is there, but does not let us in
            self.shut = True
            self.finished(self.url)
        else:
            self.failed()

    def no_page(self, now):
        """the page went on to one that does not let us in; or webOS ended the web app, for its memory"""
        self.shut = True
        self.drop_queue()
        if self.front in ("opening", "shown") and not self.asking:
            self.asking = True
            threading.Thread(target=self.alive, daemon=True).start()
        self.lost = now + 6                 # ask again then

    def alive(self):
        running = self.luna("dev/running", {})
        with self.lock:
            self.asking = False
            if '"running"' not in running or WEB_ID in running or self.page or not self.front:
                return
            self.log("the web app was ended")
            self.shut, self.front = False, "wanted"
            self.app_back()
            if self.again:                  # twice with this page
                self.front = ""
                self.failed()
            else:
                self.again = True
                self.start()

    def inspector(self):
        """for the reports: a page's link to the app that only the browser sees (location.href, a server's redirect) could
        be read there"""
        try:
            with socket.create_connection(("127.0.0.1", 9998), 3) as c:
                c.settimeout(3)
                c.sendall(b"GET /json HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n")
                d = b"".join(iter(lambda: c.recv(65536), b""))
            self.log("web inspector: answers, %d pages, ours %s" % (d.count(b"webSocketDebuggerUrl"), "there" if WEB_ID.encode() in d or self.token.encode() in d else "not there"))
        except OSError as e:
            self.log("web inspector: %s" % e)

    def restart(self):
        """the web app ends and starts again; the app's window is in front meanwhile"""
        self.log("the web app starts anew")
        self.shut = self.seen = False
        self.page = None
        if self.front in ("opening", "shown"):
            self.front = "wanted"
            self.app_back()
        self.step("starting", START_SECONDS + 3)
        self.launch(None)
        self.launch({"id": WEB_ID, "preload": "full", "keepAlive": True})

    def call(self, name, arg):
        """atlBridge.call: the page waits for the app's answer"""
        n, end = str(next(self.calls)), time.monotonic() + ANSWER_SECONDS
        with self.answered:
            self.answers[n] = None
        self.emit("call %s %s %s" % (n, name, arg))
        with self.answered:
            while self.answers[n] is None and time.monotonic() < end:
                self.answered.wait(max(0, end - time.monotonic()))
            return self.answers.pop(n) or ""

    # -------------------------------------------------------------- the page's server
    def serve(self, server):
        while True:
            c, _ = server.accept()
            threading.Thread(target=self.request, args=(c,), daemon=True).start()

    def request(self, c):
        try:
            c.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            c.settimeout(20)
            d = b""
            while b"\r\n\r\n" not in d:
                more = c.recv(65536)
                if not more or len(d) > 1 << 20:
                    return
                d += more
            head, body = d.split(b"\r\n\r\n", 1)
            lines = head.decode("latin-1").split("\r\n")
            method, target = (lines[0].split(" ") + ["", ""])[:2]
            fields = {k.strip().lower(): v.strip() for k, _s, v in (x.partition(":") for x in lines[1:])}
            key, _sep, path = target.lstrip("/").partition("/")
            if not secrets.compare_digest(key.encode(), self.token.encode()):
                self.answer(c, "404 Not Found", b"")
            elif path == "ws" and "sec-websocket-key" in fields:
                self.websocket(c, fields["sec-websocket-key"], body)
            elif method == "OPTIONS":
                self.answer(c, "200 OK", b"", more=ANY_SITE)
            elif path == "leave":  # another Android app opens a web page
                self.answer(c, "200 OK", b"")
                self.log("another app takes the web app over")
                self.drop_hold()
                self.emit("gone")
                os._exit(0)
            elif path.startswith("call/"):  # from pages of any site: the only answer they may read
                n = int(fields.get("content-length", 0))
                while len(body) < n:
                    more = c.recv(65536)
                    if not more:
                        return
                    body += more
                self.answer(c, "200 OK", self.call(urllib.parse.unquote(path[5:]), body.decode("utf-8", "replace")).encode(), more=ANY_SITE)
            elif path.startswith("f/"):
                self.file(c, urllib.parse.unquote(path[2:].partition("?")[0]), fields.get("range"))
            elif path.startswith("d/") and "html" in self.kind:
                self.answer(c, "200 OK", self.ours(self.html), "text/html; charset=utf-8")
            elif path.startswith("d/"):
                self.answer(c, "200 OK", self.html, self.kind + ("; charset=utf-8" if self.kind.startswith("text/") else ""))
            elif path.startswith("link?"):  # an app link on a page that cannot tell us (page.js, link); on_hello goes back
                self.emit("aborted " + urllib.parse.unquote(path[5:]))
                self.answer(c, "200 OK", b"<!doctype html>", "text/html; charset=utf-8")
            else:
                self.answer(c, "404 Not Found", b"")
        except (OSError, ValueError):
            pass
        finally:
            c.close()

    @staticmethod
    def answer(c, status, body, kind="text/plain; charset=utf-8", more=""):
        c.sendall(("HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %d\r\nCache-Control: no-store\r\n%sConnection: close\r\n\r\n"
                   % (status, kind, len(body), more)).encode() + body)

    def ours(self, html):
        begin = "\nwindow.__atl.begin(%d, %s);" % (self.nav, json.dumps(self.scripts))
        return with_script(html, (page_script(self.port, self.token) + begin).encode())

    def file(self, c, path, part):
        top = os.path.realpath(self.data)
        full = os.path.realpath(os.path.join(top, path))
        if not (full.startswith(os.path.join(top, "pages") + "/") or full.startswith(os.path.join(top, "assets-"))) or not os.path.isfile(full):
            self.answer(c, "404 Not Found", b"")
            return
        kind = mimetypes.guess_type(full)[0] or "application/octet-stream"
        if kind == "text/html":
            with open(full, "rb") as f:
                html = f.read()
            m = re.search(rb"(?i)charset\s*=\s*[\"']?([\w.:-]+)", html[:2048])
            self.answer(c, "200 OK", self.ours(html), kind if m else kind + "; charset=utf-8")
            return
        size, first, last = os.path.getsize(full), 0, None
        m = re.match(r"bytes=(\d+)-(\d*)$", part or "")
        if m and int(m.group(1)) < size:
            first, last = int(m.group(1)), min(int(m.group(2) or size - 1), size - 1)
        with open(full, "rb") as f:
            f.seek(first)
            d = f.read(size if last is None else last - first + 1)
        self.answer(c, "200 OK" if last is None else "206 Partial Content", d, kind,
                    "" if last is None else "Content-Range: bytes %d-%d/%d\r\n" % (first, last, size))

    def websocket(self, c, key, rest):
        c.sendall(b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: "
                  + base64.b64encode(hashlib.sha1(key.encode() + b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest()) + b"\r\n\r\n")
        c.settimeout(None)
        page = Page(c)
        for m in page.messages(rest):
            with self.lock:
                self.on_message(page, m)
        with self.lock:
            if page is self.page:
                self.page, self.lost = None, time.monotonic()

    # -------------------------------------------------------------- webOS
    def luna(self, method, payload):
        try:
            r = subprocess.run(["luna-send-pub", "-n", "1", "-w", "6000", SAM + method, json.dumps(payload)], timeout=9,
                               env={k: v for k, v in os.environ.items() if not k.startswith(("LD_", "PYTHON"))},  # ours, not the TV's
                               stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            return " ".join(r.stdout.decode("utf-8", "replace").split())
        except (OSError, subprocess.TimeoutExpired) as e:
            return repr(e)[:300]

    def launch(self, payload):
        """one after the other: the start in the background, then to the front; None ends the web app"""
        with self.launched:
            self.launches.append(payload)
            self.launched.notify()

    def launcher(self):
        while True:
            with self.launched:
                while not self.launches:
                    self.launched.wait()
                payload = self.launches.pop(0)
            if payload is None:
                self.log("close: " + self.luna("dev/closeByAppId", {"id": WEB_ID})[-300:])
                time.sleep(1.5)
                continue
            if "preload" not in payload and not self.front:
                continue                    # the WebView went away meanwhile
            self.log("launch %s: %s" % (json.dumps(payload), self.luna("launch", payload)[-300:]))

    def stop(self):
        """the web app goes with us (page.js also closes it when nobody answers any more)"""
        self.drop_hold()
        if self.page:
            self.page.send(cmd="close")
        self.luna("dev/closeByAppId", {"id": WEB_ID})
        os._exit(0)


def bind(port, token):
    """the web app's port: a helper of another Android app that still has it lets it go"""
    end = time.monotonic() + 6
    while True:
        s = socket.socket()
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            s.bind(("127.0.0.1", port))
            s.listen(16)
            return s
        except OSError:
            s.close()
            if time.monotonic() > end:
                raise
        try:
            with socket.create_connection(("127.0.0.1", port), 2) as o:
                o.sendall(("GET /%s/leave HTTP/1.1\r\n\r\n" % token).encode())
                o.recv(100)
        except OSError:
            pass
        time.sleep(0.3)


def main():
    args = dict(a[2:].partition("=")[::2] for a in sys.argv[1:] if a.startswith("--"))
    data = args["data"]
    os.makedirs(data, exist_ok=True)
    fd = os.open(os.path.join(data, "atlcbe.log"), os.O_WRONLY | os.O_CREAT | os.O_APPEND, 0o644)
    os.dup2(fd, 1)
    os.dup2(fd, 2)
    print("---- helper start: atlweb %s" % VERSION, flush=True)
    apps = os.environ.get("ATLWEB_APPS") or os.path.dirname(os.path.dirname(HERE))
    with open(os.path.join(apps, WEB_ID, "helper.json")) as f:
        conf = json.load(f)
    h = Helper(data, args.get("appid", ""), conf["port"], conf["token"])
    server = bind(h.port, h.token)
    for t, a in ((h.serve, (server,)), (h.watch, ())):
        threading.Thread(target=t, args=a, daemon=True).start()
    parent = os.getppid()

    def gone():
        while os.getppid() == parent:
            time.sleep(1)
        h.stop()
    threading.Thread(target=gone, daemon=True).start()
    signal.signal(signal.SIGTERM, lambda *_a: h.stop())
    h.control()
    h.stop()


if __name__ == "__main__":
    main()
