"""Summarize actual GPU, sound and video checks from the most recent app logs."""
import json
import os
import re
import time

_scan_cache = {}
# only these lines are kept: whole logs of every app (up to 1 MB, nine per app) stayed in the manager's memory
_WANTED = re.compile(r"AppRun: TV GL driver|atlskia: GPU drawing|AudioTrack: |\] atlvdec: OPEN codec=|first frame presented|"
                     r"NDL_DirectMediaUnload|NDL refused|NDL unavailable|Starfish failed|needs the Starfish pipeline|Mode B")


def _log_text(path):
    """a log's text (cached by size and time); "" when missing"""
    try:
        st = os.stat(path)
    except OSError:
        return ""
    key = (st.st_size, st.st_mtime)
    c = _scan_cache.get(path)
    if c and c[0] == key:
        return c[1]
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            t = "".join(l for l in f if _WANTED.search(l)) or ("\n" if st.st_size else "")  # still a run
    except OSError:
        t = ""
    _scan_cache[path] = (key, t)
    return t


def _app_runs(folder, appid):
    """the app's runs, newest first: (time, app.log text, vdec.log text); a run's trimmed earlier part included"""
    r = os.path.join(folder, appid, "run")
    out = []
    for suf in ("", ".run1", ".run2"):
        a = _log_text(os.path.join(r, "app.log" + suf))
        if not suf:
            a = _log_text(os.path.join(r, "app.log.1")) + a
        v = _log_text(os.path.join(r, "vdec.log" + suf)) if suf else _log_text(os.path.join(r, "vdec.log.1")) + _log_text(os.path.join(r, "vdec.log"))
        try:
            t = max(os.path.getmtime(os.path.join(r, n + suf)) for n in ("app.log", "nr.log") if os.path.exists(os.path.join(r, n + suf)))
        except ValueError:
            continue
        if a or v:
            out.append((t, a, v))
    return out


def _video_outcome(v):
    """the last video session in a vdec.log: (state, codec, details) or None when the app played no video"""
    sess = re.split(r"\] atlvdec: OPEN codec=", v)
    if len(sess) < 2:
        return None
    last = sess[-1]
    codec = last.split(" ", 1)[0]
    if "first frame presented" in last:
        return "ok", codec, "shown by the TV's decoder (Starfish)"
    m = re.search(r"NDL_DirectMediaUnload\(\) = \d+ \(fed (\d+), failed (\d+)\)", last)
    if m and int(m.group(1)) > 0 and int(m.group(2)) * 10 < int(m.group(1)):
        return "ok", codec, "shown by the TV's decoder (NDL)"
    for pat in (r"NDL refused: ([^\n]*)", r"NDL unavailable: ([^\n]*)", r"Starfish failed: ([^\n]*)",
                r"(\S+ needs the Starfish pipeline); refused"):
        m = re.search(pat, last)
        if m:
            return "bad", codec, m.group(1)[:80]
    return None  # opened, but nothing shown yet (closed at once): says nothing


def read(folder, prefix, probe):
    """the six lights: [(state, label, detail)] and the summary line"""
    apps = []
    ids = sorted(d for d in os.listdir(folder) if d.startswith(prefix) and os.path.isdir(os.path.join(folder, d, "run")))
    for appid in ids:
        try:
            title = json.load(open(os.path.join(folder, appid, "appinfo.json"))).get("title", appid)
        except (OSError, ValueError):
            title = appid
        for t, a, v in _app_runs(folder, appid):
            apps.append((t, title, appid, a, v))
    apps.sort(key=lambda x: -x[0])  # newest run first
    when = lambda t: time.strftime("%d %b %H:%M", time.localtime(t))

    # 1. the screen on the GPU: the probe drew a red pixel and read it back; apps the manager moved off the GPU
    g = probe
    dec = g.get("decision", "")
    px = g.get("pixel") or (g.get("wl_pixel") if g.get("wl_result") == "ok" else None)
    off = [x[1] for x in {(y[2], y[1]) for y in apps} if os.path.exists(os.path.join(folder, x[0], "run", "gpu-off"))]
    # a driver with no display without a window (Mali): the newest app start's own window check decides
    app_gl = next(((t, title, m.group(0)) for t, title, appid, a, v in apps
                   for m in [re.search(r"AppRun: TV GL driver [^\n]*", a)] if m), None)
    # AppRun decides without a window only for a driver whose check passed on a display of its own (surfaceless): one
    # with only its default display (Mali-G510, webOS 11.2) draws the test pixel there too, but apps still go by
    # their window check, and the manager's own probe (no window) always ends in ATL_GL=sw
    own_display = g.get("result") == "ok" and g.get("platform") not in (None, "", "default")
    needs_window = g.get("egl_load") == "ok" and not own_display and "wl_result" not in g
    if needs_window:
        if not app_gl:
            gpu = ("none", "Screen on GPU", "not tested yet: open an app")
        elif "GPU through the Wayland window (" in app_gl[2]:
            if off:
                gpu = ("warn", "Screen on GPU", "works; off for %s (it failed on the GPU)" % ", ".join(off[:2]))
            else:
                gpu = ("ok", "Screen on GPU", "%s drew on the GPU through its window (%s)" % (app_gl[1], when(app_gl[0])))
        else:
            gpu = ("bad", "Screen on GPU", "%s: the GPU window check failed, apps draw on the CPU (%s)" % (app_gl[1], when(app_gl[0])))
    elif "ATL_GL=sw" in dec or g.get("result") not in ("ok", "skipped", None) and g.get("wl_result") != "ok":
        gpu = ("bad", "Screen on GPU", "the GPU driver failed its check (%s): apps draw on the CPU" % (g.get("wl_result") or g.get("result")))
    elif not px:
        gpu = ("none", "Screen on GPU", "not tested yet")
    elif px.lower() != "ff0000ff":
        gpu = ("bad", "Screen on GPU", "the GPU drew a wrong colour (%s)" % px)
    elif "GSK=cairo" in dec:
        gpu = ("warn", "Screen on GPU", "the GPU draws, but its OpenGL ES is too old for GTK: screens drawn on the CPU")
    elif off:
        gpu = ("warn", "Screen on GPU", "works; off for %s (it failed on the GPU)" % ", ".join(off[:2]))
    else:
        gpu = ("ok", "Screen on GPU", "a test frame was drawn and read back")

    # 2.-6. from the apps' own runs, newest first
    skia = video = sound = av = dolby = None
    for t, title, appid, a, v in apps:
        if not skia:
            i, j = a.rfind("atlskia: GPU drawing on"), a.rfind("atlskia: GPU drawing off (")
            if j > i:
                why = a[j + 26:a.find(")", j + 26)]
                skia = ("warn", "Skia on GPU", "%s drew on the CPU: %s (%s)" % (title, why[:60], when(t)))
            elif i >= 0:
                skia = ("ok", "Skia on GPU", "%s drew with Skia on the GPU (%s)" % (title, when(t)))
        vo = _video_outcome(v) if v else None
        if not video and vo:
            video = (vo[0], "HW video", "%s: %s %s (%s)" % (title, vo[1].upper(), vo[2], when(t)))
        if not av and vo and vo[0] == "ok":
            last = v[v.rfind("] atlvdec: OPEN codec="):]
            if "Mode B: loaded with the app's audio" in last:
                av = ("ok", "A/V: new pipeline", "%s: sound and picture in the TV's pipeline, one clock (%s)" % (title, when(t)))
            elif "Mode B:" in last:
                av = ("warn", "A/V: old pipeline", "%s asked for the new pipeline but used the old one (%s)" % (title, when(t)))
            else:
                av = ("warn", "A/V: old pipeline", "%s: sound through PulseAudio next to the video (%s)" % (title, when(t)))
        if not dolby:
            m = re.search(r"Mode B: loaded with the app's audio \((E-AC-3|AC-3)", v)
            if m:
                dolby = ("ok", "Dolby passthrough", "%s: %s went to the TV as it is (%s)" % (title, m.group(1), when(t)))
            elif re.search(r"Mode B: the Load with audio failed \(AC-3", v):
                dolby = ("bad", "Dolby passthrough", "%s: the TV refused AC-3 / E-AC-3 (%s)" % (title, when(t)))
        if not sound:
            m = re.search(r"AudioTrack: [\d.]+ s playing: wrote (\d+) ms", a)
            if (m and int(m.group(1)) > 0) or "Mode B: loaded with the app's audio" in v:
                sound = ("ok", "App sound", "%s played sound (%s)" % (title, when(t)))
    lights = [gpu,
              skia or ("none", "Skia on GPU", "not tested yet: open an app with Drawing set to Skia"),
              video or ("none", "HW video", "not tested yet: play a video in an app"),
              sound or ("none", "App sound", "not tested yet: play sound in an app"),
              av or ("none", "A/V pipeline", "not tested yet: play a video in an app"),
              dolby or ("none", "Dolby passthrough", "not tried yet: needs a Dolby (AC-3) video with the new A/V pipeline")]
    n = sum(1 for x in lights if x[0] == "ok")
    tested = sum(1 for x in lights if x[0] != "none")
    gname = (g.get("wl_gl_renderer") or g.get("gl_renderer") or "").split(",")[0].strip()
    if not gname and app_gl:
        m = re.search(r"GPU through the Wayland window \(([^,)]+)", app_gl[2])
        gname = m.group(1).strip() if m else ""
    try:
        o = json.load(open("/var/run/nyx/os_info.json"))
        wv = "webOS " + o.get("webos_release", "?")
    except (OSError, ValueError):
        wv = ""
    line = " \u00b7 ".join(x for x in ("%d of %d work" % (n, tested) if tested else "nothing tested yet",
                                       "checked " + time.strftime("%H:%M"), gname, wv) if x)
    return lights, line
