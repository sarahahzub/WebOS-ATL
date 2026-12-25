"""report: problem reports for an Android app on ATL WebOS (rooted manager and no-root manager share this file).

The phone page's "Get report" downloads a zip: summary.txt (versions, TV, app, settings, the last 3 runs and the
likely causes found in the logs) plus the logs of the last 3 runs. Private details (tokens, keys, passwords,
cookies, e-mail addresses, IP and MAC addresses, URL query strings, device ids) are blanked in every file but
NO_REDACT (the TV web engine's vtables, made from the TV's system libraries only).

Logs of the last 3 runs: each start rotates <log> -> <log>.run1 -> <log>.run2 (rotate(); the shell launchers do
the same for their own logs). run/runs.log records each start and how the run ended (run_start(), run_end()), so a
report shows whether a run crashed, was closed, killed or never ended (TV turned off or restarted).

Extra logging: the phone page's switch writes <app>/run/extra-logging-on, which stays (across restarts of the app
and the TV) until the switch is turned off. At each start while it is there, the app's launcher (bin/run.sh) writes
the mark <app>/run/extra-logging (removed at a start without it), turns on the debug logs in EXTRA_ENV (logging
only, no behaviour change) and the log size limit is 4x. The page also writes <app>/run/extra-logging-next, the
one-start request that launchers made before extra-logging-on existed take (they log only their next start).
Stdlib only, Python 3.7+.
"""
import collections, io, itertools, json, os, re, time, zipfile

RUN_HEAD = 256 << 10   # a rotated log keeps its first 256 KB (start-up) ...
RUN_TAIL = 768 << 10   # ... and its last 768 KB (where it failed)
RUNS_KEEP = 2          # .run1, .run2: with the current log, the last 3 runs
EXTRA_KEEP = "extra-logging-on"     # in <app>/run/: every start logs more, until the page turns it off
EXTRA_FLAG = "extra-logging-next"   # in <app>/run/: the next start logs more (older launchers know only this)
EXTRA_MARK = "extra-logging"        # in <app>/run/: the current run logs more (bigger log limit)
EXTRA_ENV = {                       # all logging only
    "XDGSHIM_DEBUG": "1",      # window, surfaces, buffers, keys and pointer between the app and LG's compositor
    "ATL_KEY_TRACE": "4000",   # where each remote key goes (default 400 lines)
    "ATL_TOUCH_DEBUG": "1",    # pointer and touch dispatch: which view gets each click
    "ATL_HWDEC_DEBUG": "1",    # hardware video: each codec call between the app and the video helper
    "ATLVDEC_SF_DEBUG": "1",   # video helper: every frame due time on LG's media pipeline
    "ATL_SWAPDIAG": "1",       # GL apps: a content hash of the frames (reads them back from the GPU: extra only)
    "ATLCBE_DEBUG": "1",       # WebViews on the TV engine: Chromium's info logs (webview-engine.log)
}
# files made from the TV's system libraries only (engdump.py: C++ symbol names, which the token rule would blank)
NO_REDACT = ("webview-engine-layout.txt",)
EXTRA_LOG_FACTOR = 4           # log size limit x4 for that run


# ------------------------------------------------------------------------------------------------ rotation, runs
def _cut(data):
    if len(data) <= RUN_HEAD + RUN_TAIL:
        return data
    cut = len(data) - RUN_HEAD - RUN_TAIL
    note = b"\n[... ATL WebOS: %d bytes of the middle of this run left out ...]\n" % cut
    return data[:RUN_HEAD] + note + data[-RUN_TAIL:]


def rotate(path, keep=RUNS_KEEP):
    """<path> (with its trimmed earlier part <path>.1) becomes <path>.run1, .run1 -> .run2 ...; the oldest goes.
    A .prev from older versions counts as .run1. Never raises."""
    try:
        if os.path.exists(path + ".prev") and not os.path.exists(path + ".run1"):
            os.replace(path + ".prev", path + ".run1")
        for i in range(keep, 1, -1):
            if os.path.exists("%s.run%d" % (path, i - 1)):
                os.replace("%s.run%d" % (path, i - 1), "%s.run%d" % (path, i))
        parts = [p for p in (path + ".1", path) if os.path.exists(p)]
        if parts:
            data = b"".join(open(p, "rb").read() for p in parts)
            with open(path + ".run1.tmp", "wb") as f:
                f.write(_cut(data))
            os.replace(path + ".run1.tmp", path + ".run1")
            for p in parts:
                os.remove(p)
        else:
            try:
                os.remove(path + ".run1")  # this run had no such log: no stale one from an older run
            except FileNotFoundError:
                pass
    except OSError:
        pass


def _uptime():
    try:
        return float(open("/proc/uptime").read().split()[0])
    except (OSError, ValueError, IndexError):
        return 0.0


def read_runs(rundir):
    out = []
    try:
        for line in open(os.path.join(rundir, "runs.log")):
            try:
                out.append(json.loads(line))
            except ValueError:
                pass
    except OSError:
        pass
    return out


def _append_run(rundir, rec):
    p = os.path.join(rundir, "runs.log")
    lines = []
    try:
        lines = open(p).read().splitlines()[-29:]
    except OSError:
        pass
    lines.append(json.dumps(rec, sort_keys=True))
    try:
        with open(p + ".tmp", "w") as f:
            f.write("\n".join(lines) + "\n")
            f.flush()
            os.fsync(f.fileno())  # the record must survive a power cut right after it
        os.replace(p + ".tmp", p)
        os.chmod(p, 0o666)
    except OSError:
        pass


def run_start(rundir, extra=False, **kv):
    """record a start (a start right after a start, without an end, is reported as NO_END by last_runs)"""
    rec = {"ev": "start", "t": int(time.time()), "up": round(_uptime(), 1), "extra": bool(extra)}
    rec.update(kv)
    _append_run(rundir, rec)


SIGNALS = {4: "SIGILL", 6: "SIGABRT", 7: "SIGBUS", 8: "SIGFPE", 9: "SIGKILL", 11: "SIGSEGV", 15: "SIGTERM"}


def how_from_rc(rc):
    """an exit code (Popen: -N = killed by signal N; shell: 128+N) as a sentence"""
    if rc is None:
        return "closed (still running when it was stopped: closed on the TV or by webOS)"
    sig = -rc if rc < 0 else (rc - 128 if 128 < rc < 160 else 0)
    if sig == 9:
        return "killed (SIGKILL: usually the out-of-memory killer)"
    if sig in (15,):
        return "stopped (SIGTERM)"
    if sig:
        return "crashed (signal %d %s)" % (sig, SIGNALS.get(sig, ""))
    return "exited by itself (code %d)" % rc


def run_end(rundir, how, **kv):
    runs = read_runs(rundir)
    if runs and runs[-1].get("ev") == "end":
        return  # already recorded (stop after an exit)
    rec = {"ev": "end", "t": int(time.time()), "up": round(_uptime(), 1), "how": how}
    rec.update(kv)
    _append_run(rundir, rec)


def extra_on(rundir):
    """this run logs more (the launcher turned the phone page's request into the mark)"""
    return os.path.exists(os.path.join(rundir, EXTRA_MARK))


def request_extra(rundir, on=True):
    """the phone page's switch: every start of the app logs more until it is turned off (on=False)"""
    for name in (EXTRA_KEEP, EXTRA_FLAG):
        p = os.path.join(rundir, name)
        if on:
            open(p, "w").close()
            os.chmod(p, 0o666)
        else:
            try:
                os.remove(p)
            except FileNotFoundError:
                pass


def extra_requested(rundir):
    """the switch is on (or an older page asked for the next start)"""
    return any(os.path.exists(os.path.join(rundir, n)) for n in (EXTRA_KEEP, EXTRA_FLAG))


NO_END = ("no end recorded (while the app ran the TV was turned off or restarted, or its launcher was killed: "
          "out of memory, or the app service restarted)")


def last_runs(rundir, n=3):
    """[(start record, end record or None)], newest first. An end written by a shell launcher may carry only "rc";
    a start followed by another start gets NO_END; the newest start without an end is still running (or the TV
    went off during it: the next start tells)."""
    pairs, cur = [], None
    for r in read_runs(rundir):
        if r.get("ev") == "start":
            if cur:
                pairs.append((cur, {"ev": "end", "how": NO_END}))
            cur = r
        elif r.get("ev") == "end" and cur:
            e = dict(r)
            if not e.get("how"):
                e["how"] = how_from_rc(e["rc"]) if isinstance(e.get("rc"), int) else "ended"
            if "ran_s" not in e and cur.get("up") and e.get("up") and e["up"] > cur["up"]:
                e["ran_s"] = int(e["up"] - cur["up"])
            pairs.append((cur, e))
            cur = None
    if cur:
        pairs.append((cur, None))
    return list(reversed(pairs))[:n]


# ------------------------------------------------------------------------------------------------ private details
_SECRET_KEYS = (r"access[_-]?token|refresh[_-]?token|id[_-]?token|auth[_-]?token|token|api[_-]?key|apikey|secret|"
                r"client[_-]?secret|password|passwd|pwd|pass|session[_-]?id|sessionid|session|sid|auth|authorization|"
                r"cookie|set-cookie|signature|sig|jwt|bearer|private[_-]?key|otp|pin|"
                r"user(?:name)?|login|account|e-?mail|phone|msisdn|"
                r"serial|device[_-]?id|android[_-]?id|imei|imsi|adid|gaid|advertising[_-]?id|uuid|guid|mac")
_REDACT = [
    # header / JSON / key=value forms of secret names (value of 4+ chars; "key 108" style lines stay)
    (re.compile(r"(?i)(\"?\b(?:%s)\"?\s*[=:]\s*\"?)([^\s\"&,;}{\]\[]{4,})" % _SECRET_KEYS), r"\1<hidden>"),
    (re.compile(r"(?i)\b(bearer|basic)\s+[A-Za-z0-9._~+/=-]{8,}"), r"\1 <hidden>"),
    (re.compile(r"\beyJ[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}"), "<jwt>"),
    (re.compile(r"(?i)\b([a-z][a-z0-9+.-]*://)[^/\s:@]+:[^/\s@]+@"), r"\1<user>:<hidden>@"),   # user:pass@ in URLs
    (re.compile(r"(?i)(\b[a-z][a-z0-9+.-]*://[^\s?\"'<>]*)\?[^\s\"'<>]+"), r"\1?<query hidden>"),
    (re.compile(r"[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}"), "<email>"),
    (re.compile(r"(?i)\b(?:[0-9a-f]{2}[:-]){5}[0-9a-f]{2}\b"), "<mac>"),
    (re.compile(r"\b(?!(?:127|0)\.)(?:25[0-5]|2[0-4]\d|1?\d?\d)(?:\.(?:25[0-5]|2[0-4]\d|1?\d?\d)){3}\b"), "<ip>"),
    (re.compile(r"(?i)\b(?:[0-9a-f]{1,4}:){4,7}[0-9a-f]{1,4}\b"), "<ip6>"),
    # long random-looking strings (keys, tokens): letters and digits mixed, 32+ chars, not plain hex (hashes stay)
    (re.compile(r"\b(?=[A-Za-z0-9_-]*[a-z])(?=[A-Za-z0-9_-]*[A-Z])(?=[A-Za-z0-9_-]*\d)[A-Za-z0-9_-]{32,}\b"),
     "<token>"),
]


def redact(text):
    """blank private details; returns (text, number of replacements)"""
    n = 0
    for rx, rep in _REDACT:
        text, k = rx.subn(rep, text)
        n += k
    return text, n


# ------------------------------------------------------------------------------------------------ likely causes
_CAUSES = [
    (r"heap\.cc:\d+\] Check failed", "the TV refused the memory Android reserves at the start of every app (Java heap)"),
    (r"LicenseCheckException|Check that Google Play is enabled|LicenseActivity.*ERROR_DIALOG",
     "Google Play licence check (pairip): the app "
     "refuses to run without the Play Store; not supported yet (pending Play fix)"),
    (r"com\.pairip\.VMRunner", "Google Play anti-tamper VM (pairip VMRunner): not supported"),
    # (not "Failed to acquire ContentProviderClient": most apps log it once and run fine)
    (r"GooglePlayServicesNotAvailable|SERVICE_NOT_AVAILABLE|Google Play services (is|are) (missing|not available)",
     "needs Google Play services (not available on the TV)"),
    (r"only has 64-bit \(arm64-v8a\) native libraries|refused .*64-bit", "64-bit only app: the 32-bit runtime cannot "
     "run it"),
    (r"UnsatisfiedLinkError", "a native library or function is missing (UnsatisfiedLinkError)"),
    (r"ClassNotFoundException|NoClassDefFoundError", "a Java class is missing (ClassNotFound / NoClassDefFound)"),
    (r"NoSuchMethodError|NoSuchFieldError|AbstractMethodError", "an Android API method is missing in ATL"),
    # video player (ExoPlayer / media3) errors, by error code
    (r"ERROR_CODE_PARSING_(CONTAINER|MANIFEST)_(UNSUPPORTED|MALFORMED)",
     "video player: the link is not a format it recognised (often an HLS playlist the app opened as a plain video "
     "file, i.e. the app or its source marked the link wrongly, or an error page instead of the video)"),
    (r"ERROR_CODE_IO_BAD_HTTP_STATUS|InvalidResponseCodeException", "video player: the server refused the link "
     "(HTTP error: expired, geo-blocked or needs a login)"),
    (r"ERROR_CODE_IO_NETWORK_CONNECTION_(FAILED|TIMEOUT)", "video player: network connection failed"),
    (r"ERROR_CODE_DECODER_(INIT|QUERY)_FAILED|ERROR_CODE_DECODING_FAILED|DecoderInitializationException",
     "video player: the video decoder failed (try Video: Software in the app settings)"),
    (r"ERROR_CODE_[A-Z_]+ \(\d+\)", "video player error (see the evidence line for the code)"),
    (r"Could not create an Android GL environment|Could not create surface from invalid Android context|"
     r"eglInitialize failed|EGL_NOT_INITIALIZED|CheckGLExtensions failed",
     "the app draws with OpenGL (Flutter or a game engine) and got no GL context. No-root build: it needs LG's GPU "
     "driver (apk.conf ENV_ATL_GL=lg, set at install by manager 0.1.5+ for Flutter, Unity, Godot, libGDX apps: "
     "Reinstall it)"),
    (r"(?i)widevine|MediaDrm", "DRM-protected video (Widevine): not supported"),
    (r"UnknownHostException|ConnectException|SSLHandshakeException|SocketTimeoutException", "network errors "
     "(no connection, DNS or TLS)"),
    (r"Out of memory|OutOfMemoryError|lowmemorykiller|Killed process", "out of memory"),
    # the TV web engine helper (native/atlcbe): its own crash report and layout check (webview-helper.log)
    (r"atlcbe .*CRASH in the web engine", "the TV web engine (WebView helper) crashed: webview-helper.log has "
     "where, webview-engine-layout.txt this TV's engine layout"),
    (r"atlcbe .*vtables differ from layout|atlcbe .*unknown engine layout", "this TV's web engine differs from the "
     "engine layouts ATL knows: webview-engine-layout.txt has what a fix needs"),
    (r"SIGSEGV|signal 11\b", "native crash (SIGSEGV)"),
    (r"SIGABRT|signal 6\b|Abort message", "native abort (SIGABRT)"),
    (r"FATAL EXCEPTION|Uncaught exception|AndroidRuntime", "uncaught Java exception"),
    (r"WebView.*(not|unavailable|placeholder)|ATL_UGLY_ENABLE_WEBVIEW", "the app needs a WebView"),
]
_EXC = re.compile(r"\b((?:[a-z][\w$]*\.)+[A-Z][\w$]*(?:Exception|Error))\b(?::\s*(.{0,140}))?")


def analyze(text):
    """likely causes in a log: [(cause, count, first evidence line)], most specific first"""
    lines = text.replace("\x00", "").splitlines()  # ATL's log lines may start with a NUL byte
    out = []
    for rx, cause in _CAUSES:
        r = re.compile(rx)
        hits = [l for l in lines if r.search(l)]
        if hits:
            out.append((cause, len(hits), hits[0].strip()[:200]))
    if sum(c.startswith("video player") for c, _, _ in out) > 1:  # a specific code matched: drop the generic one
        out = [x for x in out if not x[0].startswith("video player error (")]
    # the first exception that matters: a fatal one, then an error-level one, then any (some warnings are noise)
    cand = [l for l in lines if _EXC.search(l) and "WindowInsetsCompat" not in l]
    fatal = re.compile(r"FATAL|Caused by|Uncaught|Exception in thread|E/AndroidRuntime")
    first_exc = (next((l for l in cand if fatal.search(l)), None)
                 or next((l for l in cand if re.match(r"\s*E/", l)), None) or (cand[0] if cand else None))
    if first_exc and all(ev != first_exc.strip()[:200] for _, _, ev in out):
        out.append(("first Java exception in the log", 1, first_exc.strip()[:200]))
    held = sum(1 for l in lines if "stopped releasing frames" in l)  # vdec.log (hardware video)
    if held >= 30:
        ev = next(l for l in lines if "stopped releasing frames" in l).strip()[:200]
        out.append(("video stutter: the app held back frames %d times (the player fell behind: CPU, network or "
                    "audio clock)" % held, held, ev))
    stubs = {}
    for l in lines:
        m = re.search(r"ATLSTUB: (\S+)", l)
        if m:
            stubs[m.group(1)] = stubs.get(m.group(1), 0) + 1
    if stubs:
        top = sorted(stubs.items(), key=lambda x: -x[1])[:5]
        out.append(("(info) Android APIs that ATL only stubs, most called", len(stubs),
                    ", ".join("%s (%d)" % t for t in top)[:200]))
    return out


# ------------------------------------------------------------------------------------------------ the report
def read_log(path, limit=4 << 20):
    """a log as bytes, or None: a line that repeats is there once, with a count (a crash can write the same line
    thousands of times). Over the limit its first quarter and its end stay: the cause is often at the start"""
    head, tail, cut = [], collections.deque(), 0
    room, kept = limit // 4, 0
    try:
        with open(path, "rb") as f:
            for line, same in itertools.groupby(f):
                more = sum(1 for _ in same) - 1
                if more:
                    line += b"[... ATL WebOS: the line above %d more times ...]\n" % more
                if not tail and len(line) <= room:
                    head.append(line)
                    room -= len(line)
                    continue
                tail.append(line)
                kept += len(line)
                while kept > limit - limit // 4 and len(tail) > 1:
                    kept -= len(tail[0])
                    cut += len(tail.popleft())
    except OSError:
        return None
    if cut:
        head.append(b"[... ATL WebOS: %d bytes of the middle left out ...]\n" % cut)
    return b"".join(head) + b"".join(tail)[-limit:]


def _when(t):
    return time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(t)) if t else "?"


def tv_info():
    """TV model, webOS, kernel, RAM, as far as this process may read them"""
    info = {}
    try:
        info["TV model"] = open("/etc/prefs/properties/machineName").read().strip()
    except OSError:
        pass
    try:
        o = json.load(open("/var/run/nyx/os_info.json"))
        info["webOS"] = "%s (%s)" % (o.get("webos_release", "?"), o.get("webos_build_id", "?"))
    except (OSError, ValueError):
        pass
    u = os.uname()
    info["Kernel"] = "%s %s" % (u.release, u.machine)
    try:
        m = {l.split(":")[0]: int(l.split()[1]) // 1024 for l in open("/proc/meminfo") if ":" in l}
        info["RAM"] = "%d MB, %d MB available now" % (m.get("MemTotal", 0), m.get("MemAvailable", 0))
    except (OSError, ValueError, IndexError):
        pass
    return info


def app_files(logs):
    """[(name in the zip, path)] of run 0 (current), 1 and 2 of each log. logs: [(name, path of the current log)]"""
    out = []
    for i, suf in enumerate(("", ".run1", ".run2")):
        for n, base in logs:
            if i == 0 and os.path.exists(base + ".1"):  # trimmed earlier part of the current run
                out.append(("run0-latest/%s.earlier-part" % n, base + ".1"))
            p = base + suf
            if os.path.exists(p):
                out.append(("run%d%s/%s" % (i, "-latest" if i == 0 else "", n), p))
    return out


def build(title, fields, runs, files, extra_text=None):
    """zip bytes: summary.txt + files (all text redacted). fields: [(label, value)], runs: last_runs(),
    files: [(name in zip, path or bytes)]."""
    texts, n_hidden = [], 0
    for name, src in files:
        data = src if isinstance(src, (bytes, bytearray)) else read_log(src)
        if data is None:
            continue
        if name.split("/")[-1] in NO_REDACT:
            texts.append((name, data.decode("utf-8", "replace")))
            continue
        t, k = redact(data.decode("utf-8", "replace"))
        n_hidden += k
        texts.append((name, t))
    # likely causes: the newest run (usually the one the user just reproduced, then closed), and the newest run that
    # did not end normally (crash, kill, TV off) if that is an older one
    bad = next((i for i, (st, en) in enumerate(runs) if en and not en.get("how", "").startswith("closed")), None)
    picks = [0] + ([bad] if bad else [])

    def run_logs(i):  # (the web engine helper's log holds every run: read with the newest)
        return "\n".join(t for n, t in texts if (n.split("/")[0].startswith("run%d" % i)
                         and ("app.log" in n or "system.log" in n or "vdec.log" in n))
                         or (i == 0 and n == "webview-helper.log"))
    sections = [(i, analyze(run_logs(i))) for i in picks] if runs else []
    s = ["ATL WebOS problem report: %s" % title, "made %s" % _when(time.time()), ""]
    s += ["%-16s %s" % (k + ":", v) for k, v in fields]
    if runs:
        s += ["", "Last runs (newest first):"]
    for i, (st, en) in enumerate(runs):
        s.append("  run%d  started %s%s, %s%s" % (i, _when(st.get("t")), " [extra logging]" if st.get("extra") else "",
                                                  (en or {}).get("how", "still running or no end recorded"),
                                                  ", ran %d s" % en["ran_s"] if en and en.get("ran_s") else ""))
    for i, causes in sections:
        why = "the newest run" if i == 0 else "the newest run that did not end normally"
        s += ["", "Likely causes in run%d (%s):" % (i, why)]
        s += ["  - %s (%dx)\n      %s" % (c, k, ev) for c, k, ev in causes] or ["  none found in its log"]
    if extra_text:
        s += ["", extra_text]
    s += ["", "Private details blanked: %d (tokens, keys, passwords, cookies, e-mail, IP/MAC addresses, URL "
          "query strings, device ids)." % n_hidden]
    summary = "\n".join(s) + "\n"
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("summary.txt", summary)
        for name, t in texts:
            z.writestr(name + ("" if name.endswith((".log", ".txt")) else ".txt"), t)
    return b.getvalue(), summary


def _conf(path):
    c = {}
    try:
        for line in open(path):
            if "=" in line:
                k, v = line.rstrip("\n").split("=", 1)
                c[k] = v
    except OSError:
        pass
    return c


def _sha256(path):
    import hashlib
    h = hashlib.sha256()
    try:
        with open(path, "rb") as f:
            for b in iter(lambda: f.read(1 << 20), b""):
                h.update(b)
        return h.hexdigest()
    except OSError:
        return "?"


def lines_about(path, key, n=300):
    """the last n lines of a log that mention key (atld.log lines of one app), as bytes"""
    data = read_log(path)
    if not data:
        return None
    lines = [l for l in data.decode("utf-8", "replace").splitlines() if key in l][-n:]
    return ("\n".join(lines) + "\n").encode() if lines else None


def app_report(appid, appdir, logs, fields, files=(), apk=None, settings=None):
    """(zip bytes, summary text, file name) for one app.
    logs: [(name, base path)] of the logs kept for 3 runs; files: [(name, path or bytes)] extra (current only);
    fields: [(label, value)] of the manager (versions); apk: path of the app's APK; settings: {key: value}."""
    info = {}
    try:
        info = json.load(open(os.path.join(appdir, "appinfo.json")))
    except (OSError, ValueError):
        pass
    c = _conf(os.path.join(appdir, "apk.conf"))
    apk = os.path.join(appdir, apk or c.get("APK") or "app.apk")  # apk.conf may name it relative to the app
    title = info.get("title", appid)
    f = list(fields) + [("App", "%s (%s)" % (title, appid)), ("Package", c.get("PKG") or "?"),
                        ("APK", "%s, %.1f MB, sha256 %s" % (os.path.basename(apk),
                                                            os.path.getsize(apk) / 1048576 if os.path.exists(apk)
                                                            else 0, _sha256(apk)))]
    keep = {k: v for k, v in c.items() if k not in ("APK", "PKG")}
    keep.update(settings or {})
    f.append(("Settings", ", ".join("%s=%s" % kv for kv in sorted(keep.items())) or "defaults"))
    f += list(tv_info().items())
    zf = app_files(logs) + [x for x in files if x[1] is not None]
    runs = last_runs(os.path.join(appdir, "run"))
    note = None if runs else ("No runs recorded yet: the app was not started since it was added or updated (apps "
                              "added with an older manager record runs only after a Reinstall).")
    z, summary = build(title, f, runs, zf, extra_text=note)
    return z, summary, "webosatl-report-%s-%s.zip" % (safe_name(title), time.strftime("%Y%m%d-%H%M%S"))


def tv_report(apps, fields, files=()):
    """(zip bytes, summary, file name) for the whole TV: every app's last runs, the manager's own logs.
    apps: [(appid, appdir)]"""
    f = list(fields) + list(tv_info().items())
    lines = []
    for appid, appdir in apps:
        try:
            title = json.load(open(os.path.join(appdir, "appinfo.json"))).get("title", appid)
        except (OSError, ValueError):
            title = appid
        runs = last_runs(os.path.join(appdir, "run"), 1)
        how = ((runs[0][1] or {}).get("how", "still running or no end recorded") if runs
               else "no runs recorded (not started since it was added, or added with an older manager)")
        lines.append("  %-28s %s" % (title[:28], how if not runs else "%s: %s" % (_when(runs[0][0].get("t")), how)))
    extra = "Apps (last run):\n" + ("\n".join(lines) if lines else "  none installed")
    z, summary = build("all apps", f, [], list(files), extra_text=extra)
    return z, summary, "webosatl-report-all-%s.zip" % time.strftime("%Y%m%d-%H%M%S")


def safe_name(s):
    return re.sub(r"[^A-Za-z0-9._-]+", "_", s)[:60] or "app"


# ------------------------------------------------------------------------------------------------ QR code
def qr_png(text, scale=8, border=4):
    """PNG bytes of a QR code for text (dark on white), or None without qrcodegen.py next to this file"""
    try:
        import qrcodegen
    except ImportError:
        return None
    import struct, zlib
    q = qrcodegen.QrCode.encode_text(text, qrcodegen.QrCode.Ecc.MEDIUM)
    n = q.get_size()
    w = (n + 2 * border) * scale
    rows = []
    for y in range(w):
        my = y // scale - border
        row = bytearray([0])
        for x in range(w):
            mx = x // scale - border
            row.append(0 if 0 <= mx < n and 0 <= my < n and q.get_module(mx, my) else 255)
        rows.append(bytes(row))

    def chunk(k, d):
        return struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d) & 0xffffffff)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, w, 8, 0, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b""))
