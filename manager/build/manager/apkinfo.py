#!/usr/bin/env python3
"""apkinfo: package, label, launcher activity, Android TV flag and a PNG launcher icon of an APK.

Standard library only (runs on the TV). Parses the binary AndroidManifest.xml and resources.arsc itself.
Icon: the highest-density PNG of the app's icon resource; for adaptive icons (XML) the PNG behind the foreground
layer, else a legacy PNG of the same resource, else the biggest launcher-looking PNG in the APK. Vector-only icons
give None (the caller uses a default icon).

  python3 apkinfo.py app.apk [icon-out.png]
"""
import json, os, struct, sys, zipfile

A_NAME, A_LABEL, A_ICON, A_DRAWABLE, A_ROUNDICON = 0x01010003, 0x01010001, 0x01010002, 0x01010199, 0x0101052C
MAIN = "android.intent.action.MAIN"
LAUNCHER = "android.intent.category.LAUNCHER"
LEANBACK = "android.intent.category.LEANBACK_LAUNCHER"


def u16(b, o):
    return struct.unpack_from("<H", b, o)[0]


def u32(b, o):
    return struct.unpack_from("<I", b, o)[0]


class _Strings:
    """ResStringPool at offset o, each string decoded when it is asked for: a table has thousands, info() needs a few"""

    def __init__(self, b, o):
        self.b, self.o = b, o
        self.header, self.size = u16(b, o + 2), u32(b, o + 4)
        self.count = u32(b, o + 8)
        self.utf8 = u32(b, o + 16) & 0x100
        self.start = u32(b, o + 20)

    def __len__(self):
        return self.count

    def __getitem__(self, i):
        if i < 0 or i >= self.count:
            raise IndexError(i)
        b, o, hsz, sstart, utf8 = self.b, self.o, self.header, self.start, self.utf8
        p = o + sstart + u32(b, o + hsz + 4 * i)
        try:
            if utf8:
                ln = b[p]
                p += 2 if ln & 0x80 else 1  # utf-16 length
                ln = b[p]
                if ln & 0x80:
                    ln = ((ln & 0x7F) << 8) | b[p + 1]
                    p += 2
                else:
                    p += 1
                return b[p:p + ln].decode("utf-8", "replace")
            else:
                ln = u16(b, p)
                p += 2
                if ln & 0x8000:
                    ln = ((ln & 0x7FFF) << 16) | u16(b, p)
                    p += 2
                return b[p:p + 2 * ln].decode("utf-16-le", "replace")
        except (IndexError, struct.error):
            return ""


def string_pool(b, o):
    """ResStringPool at offset o -> list of str, its size"""
    pool = _Strings(b, o)
    return list(pool), pool.size


def axml(b):
    """binary XML -> list of (event, tag, attrs) with attrs {name_or_resid: (type, data, raw str)}"""
    strings, resmap, ev = [], [], []
    o = u16(b, 2)
    while o + 8 <= len(b):
        t, size = u16(b, o), u32(b, o + 4)
        if size < 8:
            break
        if t == 0x0001:
            strings, _ = string_pool(b, o)
        elif t == 0x0180:
            resmap = [u32(b, o + 8 + 4 * i) for i in range((size - 8) // 4)]
        elif t == 0x0102:
            name = u32(b, o + 16 + 4)
            astart, asize, acount = u16(b, o + 16 + 8), u16(b, o + 16 + 10), u16(b, o + 16 + 12)
            attrs = {}
            for i in range(acount):
                p = o + 16 + astart + i * asize
                an, raw, dtype, data = u32(b, p + 4), u32(b, p + 8), b[p + 15], u32(b, p + 16)
                rs = strings[raw] if raw < len(strings) else None
                key = resmap[an] if an < len(resmap) and resmap[an] else (strings[an] if an < len(strings) else an)
                v = (dtype, data, rs)
                attrs[key] = v
                if an < len(strings):
                    attrs.setdefault(strings[an], v)
            ev.append(("start", strings[name] if name < len(strings) else "", attrs))
        elif t == 0x0103:
            name = u32(b, o + 16 + 4)
            ev.append(("end", strings[name] if name < len(strings) else "", {}))
        o += size
    return ev, strings


class Arsc:
    """resources.arsc: res id -> [(config dict, (type, data))], global strings"""

    def __init__(self, b):
        self.data = b
        self.types = {}
        self.strings = []
        o = u16(b, 2)
        while o + 8 <= len(b):
            t, size = u16(b, o), u32(b, o + 4)
            if t == 0x0001:
                self.strings = _Strings(b, o)
            elif t == 0x0200:
                self._package(b, o, size)
            if size < 8:
                break
            o += size

    def _package(self, b, o, psize):
        pid = u32(b, o + 8)
        hsz = u16(b, o + 2)
        p = o + hsz
        end = o + psize
        while p + 8 <= end:
            t, h, size = u16(b, p), u16(b, p + 2), u32(b, p + 4)
            if size < 8:
                break
            if t == 0x0201:
                prefix = (pid << 8) | b[p + 8]
                self.types.setdefault(prefix, []).append((p, h))
            p += size

    @staticmethod
    def _offset(b, table, flags, count, index):
        """where entry index of a type starts, None if it has none"""
        if flags & 1:  # sparse, sorted pairs of entry number and offset in words
            lo, hi = 0, count
            while lo < hi:
                mid = (lo + hi) // 2
                item, off = struct.unpack_from("<HH", b, table + 4 * mid)
                if item == index:
                    return off * 4
                if item < index:
                    lo = mid + 1
                else:
                    hi = mid
            return None
        if index >= count:
            return None
        if flags & 2:
            off = u16(b, table + 2 * index)
            return None if off == 0xFFFF else off * 4
        off = u32(b, table + 4 * index)
        return None if off == 0xFFFFFFFF else off

    def _entries(self, rid):
        """[(config dict, (type, data))] of one resource, in the order of the table"""
        b = self.data
        for p, h in self.types.get(rid >> 16, ()):
            off = self._offset(b, p + h, b[p + 9], u32(b, p + 12), rid & 0xFFFF)
            if off is None:
                continue
            e = p + u32(b, p + 16) + off
            try:
                esize, eflags = u16(b, e), u16(b, e + 2)
                if eflags & 0x0001:  # complex (bag): not needed
                    continue
                if eflags & 0x0008:  # compact entry: data in the key field
                    val = (eflags >> 8, u32(b, e + 4))
                else:
                    v = e + esize
                    val = (b[v + 3], u32(b, v + 4))
            except (IndexError, struct.error):
                continue
            c = p + 20
            csize = u32(b, c)
            cfg = {"lang": b[c + 8:c + 10].rstrip(b"\0").decode("latin-1") if csize >= 12 else "",
                   "density": u16(b, c + 14) if csize >= 16 else 0}
            yield cfg, val

    def values(self, rid, depth=0):
        """[(cfg, (type, data))] following references"""
        out = []
        for cfg, (t, d) in self._entries(rid):
            if t == 0x01 and depth < 5 and d != rid:
                out += [(cfg, v) for _, v in self.values(d, depth + 1)]
            else:
                out.append((cfg, (t, d)))
        return out

    def string(self, rid):
        vals = [(c, v) for c, v in self.values(rid) if v[0] == 0x03]
        vals.sort(key=lambda cv: (cv[0]["lang"] not in ("", "en"), cv[0]["lang"] != ""))
        return self.strings[vals[0][1][1]] if vals and vals[0][1][1] < len(self.strings) else None

    def files(self, rid):
        """[(density, path)] best density first (anydpi xml last among same)"""
        out = []
        for c, (t, d) in self.values(rid):
            if t == 0x03 and d < len(self.strings):
                out.append((c["density"], self.strings[d]))
        dscore = lambda den: -1 if den in (0xFFFE, 0xFFFF) else den  # anydpi / nodpi
        out.sort(key=lambda dp: (dp[1].endswith(".png"), dscore(dp[0])), reverse=True)
        return out


def info(apk):
    r = {"package": None, "label": None, "activity": None, "leanback": False, "icon_png": None, "icon_source": None}
    with zipfile.ZipFile(apk) as z:
        names = set(z.namelist())
        ev, _ = axml(z.read("AndroidManifest.xml"))
        arsc = Arsc(z.read("resources.arsc")) if "resources.arsc" in names else None
        app_label = app_icon = None
        stack, cur_act, filt = [], None, None
        acts = []
        for kind, tag, at in ev:
            if kind == "start":
                stack.append(tag)
                if tag == "manifest":
                    v = at.get("package")
                    r["package"] = v[2] if v else None
                elif tag == "application":
                    app_label, app_icon = at.get(A_LABEL) or at.get("label"), at.get(A_ICON) or at.get("icon")
                elif tag in ("activity", "activity-alias"):
                    n = at.get(A_NAME) or at.get("name")
                    cur_act = {"name": n[2] if n else None, "main": False, "launcher": False, "leanback": False}
                    acts.append(cur_act)
                elif tag == "intent-filter":
                    filt = set()
                elif tag in ("action", "category") and filt is not None:
                    n = at.get(A_NAME) or at.get("name")
                    if n and n[2]:
                        filt.add(n[2])
                elif tag == "uses-feature":
                    n = at.get(A_NAME) or at.get("name")
                    if n and n[2] == "android.software.leanback":
                        r["leanback"] = r["leanback"] or None  # declares TV support; LEANBACK_LAUNCHER decides
            else:
                if tag == "intent-filter" and filt is not None and cur_act is not None:
                    if MAIN in filt:
                        cur_act["main"] = True
                        cur_act["launcher"] |= LAUNCHER in filt
                        cur_act["leanback"] |= LEANBACK in filt
                    filt = None
                elif tag in ("activity", "activity-alias"):
                    cur_act = None
                if stack:
                    stack.pop()
        pick = [a for a in acts if a["leanback"]] or [a for a in acts if a["launcher"]] or [a for a in acts if a["main"]]
        r["leanback"] = any(a["leanback"] for a in acts)
        if pick and pick[0]["name"]:
            n = pick[0]["name"]
            if n.startswith(".") and r["package"]:
                n = r["package"] + n
            r["activity"] = n.replace(".", "/") if "/" not in n else n
        if app_label:
            t, d, raw = app_label
            if t == 0x03 and raw:
                r["label"] = raw
            elif t == 0x01 and arsc:
                r["label"] = arsc.string(d)
        r["icon_png"], r["icon_source"] = _icon(z, names, arsc, app_icon)
    return r


A_EXTRACTNATIVELIBS = 0x010104EA


def native_libs_in_apk(apk):
    """"lib/<abi>/" when Android loads this APK's 32-bit native libraries straight from the APK: the manifest says
    android:extractNativeLibs="false" and every library of that ABI is stored uncompressed (the APK is then not
    unpacked on Android, and dladdr names a library "<apk>!/lib/<abi>/<name>"); else None"""
    try:
        with zipfile.ZipFile(apk) as z:
            ev, _ = axml(z.read("AndroidManifest.xml"))
            v = None
            for kind, tag, at in ev:
                if kind == "start" and tag == "application":
                    v = at.get(A_EXTRACTNATIVELIBS) or at.get("extractNativeLibs")
                    break
            if not v or not (v[0] == 0x12 and v[1] == 0 or (v[2] or "").lower() == "false"):
                return None
            for abi in ("lib/armeabi-v7a/", "lib/armeabi/"):
                libs = [i for i in z.infolist() if i.filename.startswith(abi) and i.filename.endswith(".so")]
                if libs:
                    return abi if all(i.compress_type == zipfile.ZIP_STORED for i in libs) else None
    except (OSError, KeyError, ValueError, zipfile.BadZipFile, struct.error, IndexError):
        pass
    return None


ICON_PX = 192
RT_PREFIXES = ("/tmp/atl32/atl", "/tmp/atlnr/atl")  # rooted runtime mount link, no-root runtime link


def _atlimg(data, suffix):
    """data (WebP/PNG bytes or SVG text) -> ICON_PX square PNG, with atlimg (next to this file) on the ATL runtime's
    loader and libraries (gdk-pixbuf, librsvg, libwebp). None if the runtime or atlimg is missing."""
    import subprocess
    import tempfile
    exe = os.path.join(os.path.dirname(os.path.abspath(__file__)), "atlimg")
    rt = next((p for p in RT_PREFIXES if os.path.exists(p + "/sys/lib/ld-linux.so.3")), None)
    if not rt or not os.path.exists(exe):
        return None
    with tempfile.TemporaryDirectory() as td:
        src, dst = os.path.join(td, "in" + suffix), os.path.join(td, "out.png")
        with open(src, "wb") as f:
            f.write(data if isinstance(data, bytes) else data.encode())
        env = {"GDK_PIXBUF_MODULE_FILE": rt + "/sys/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache", "PATH": "/usr/bin:/bin"}
        r = subprocess.run([rt + "/sys/lib/ld-linux.so.3", "--library-path", rt + "/sys/lib", exe, src, dst,
                            str(ICON_PX)], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, timeout=30)
        if r.returncode != 0 or not os.path.exists(dst):
            sys.stderr.write("apkinfo: atlimg: %s\n" % r.stderr.decode(errors="replace").strip())
            return None
        with open(dst, "rb") as f:
            return f.read()


def _f32(d):
    return struct.unpack("<f", struct.pack("<I", d & 0xFFFFFFFF))[0]


def _num(v, default=0.0):
    """AXML attribute value -> float (float, int, dimension in its unit)"""
    if not v:
        return default
    t, d = v[0], v[1]
    if t == 0x04:
        return _f32(d)
    if t in (0x10, 0x11):
        return float(d if d < 0x80000000 else d - 0x100000000)
    if t == 0x05:  # complex dimension: mantissa << 8 | radix << 4 | unit
        mant = d >> 8
        if mant & 0x800000:
            mant -= 0x1000000
        return mant * (1.0, 1 / 128.0, 1 / 32768.0, 1 / 8388608.0)[(d >> 4) & 3]
    if t == 0x03 and v[2]:
        try:
            return float(v[2])
        except ValueError:
            return default
    return default


def _color(arsc, v):
    """AXML color value (literal or @color reference) -> (#rrggbb, alpha 0..1) or None"""
    if not v:
        return None
    t, d = v[0], v[1]
    if t == 0x01 and arsc:
        for _, (tt, dd) in arsc.values(d):
            if 0x1c <= tt <= 0x1f:
                t, d = tt, dd
                break
        else:
            return None
    if 0x1c <= t <= 0x1f:
        a = (d >> 24) & 0xFF if t in (0x1c, 0x1e) else 0xFF
        return "#%06x" % (d & 0xFFFFFF), a / 255.0
    if t == 0x03 and v[2] and v[2].startswith("#"):
        s = v[2][1:]
        if len(s) in (3, 4):
            s = "".join(c * 2 for c in s)
        if len(s) == 6:
            return "#" + s, 1.0
        if len(s) == 8:
            return "#" + s[2:], int(s[:2], 16) / 255.0
    return None


def _esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace('"', "&quot;")


def _vector_svg(z, arsc, path):
    """Android VectorDrawable (binary XML) -> (svg text, viewport w, h), or None if it is not a vector"""
    ev, _ = axml(z.read(path))
    out, vw, vh, clip_n = [], 24.0, 24.0, [0]
    root = None
    for kind, tag, at in ev:
        g = lambda n, at=at: at.get(n)
        if kind == "start":
            if root is None:
                root = tag
                if tag != "vector":
                    return None
                vw, vh = _num(g("viewportWidth"), 24.0), _num(g("viewportHeight"), 24.0)
                alpha = _num(g("alpha"), 1.0)
                out.append('<g opacity="%g">' % alpha)
            elif tag == "group":
                px, py = _num(g("pivotX")), _num(g("pivotY"))
                tx, ty = _num(g("translateX")), _num(g("translateY"))
                rot, sx, sy = _num(g("rotation")), _num(g("scaleX"), 1.0), _num(g("scaleY"), 1.0)
                out.append('<g transform="translate(%g,%g) rotate(%g) scale(%g,%g) translate(%g,%g)">'
                           % (tx + px, ty + py, rot, sx, sy, -px, -py))
            elif tag == "clip-path":
                pd = g("pathData")
                if pd and pd[2]:
                    clip_n[0] += 1
                    cid = "c%d" % clip_n[0]
                    out.append('<clipPath id="%s"><path d="%s"/></clipPath><g clip-path="url(#%s)">'
                               % (cid, _esc(pd[2]), cid))
                else:
                    out.append("<g>")
            elif tag == "path":
                pd = g("pathData")
                if not pd or not pd[2]:
                    out.append("<g>")
                    continue
                fill, stroke = _color(arsc, g("fillColor")), _color(arsc, g("strokeColor"))
                fa, sa = _num(g("fillAlpha"), 1.0), _num(g("strokeAlpha"), 1.0)
                rule = "evenodd" if (g("fillType") and g("fillType")[1] == 1) else "nonzero"
                a = ['d="%s"' % _esc(pd[2]), 'fill-rule="%s"' % rule]
                a.append('fill="%s" fill-opacity="%g"' % (fill[0], fill[1] * fa) if fill else 'fill="none"')
                if stroke:
                    a.append('stroke="%s" stroke-opacity="%g" stroke-width="%g"'
                             % (stroke[0], stroke[1] * sa, _num(g("strokeWidth"), 0.0)))
                out.append("<g><path %s/>" % " ".join(a))
            else:
                out.append("<g>")
        else:
            out.append("</g>")
    if root != "vector":
        return None
    svg = ('<svg xmlns="http://www.w3.org/2000/svg" width="%g" height="%g" viewBox="0 0 %g %g">%s</svg>'
           % (vw, vh, vw, vh, "".join(out)))
    return svg, vw, vh


def _layer_svg(z, names, arsc, v):
    """one adaptive-icon layer (drawable reference) -> SVG fragment drawn in a 108 x 108 box, or None"""
    if not v:
        return None
    c = _color(arsc, v)
    if c:
        return '<rect width="108" height="108" fill="%s" fill-opacity="%g"/>' % c
    if v[0] != 0x01 or not arsc:
        return None
    import base64
    for _, p in arsc.files(v[1]):
        if p not in names:
            continue
        if p.endswith(".xml"):
            r = _vector_svg(z, arsc, p)
            if r:
                svg, vw, vh = r
                inner = svg[svg.index(">") + 1:-len("</svg>")]
                return '<g transform="scale(%g,%g)">%s</g>' % (108.0 / vw, 108.0 / vh, inner)
            continue
        d = z.read(p)
        if d[:4] == b"RIFF":
            d = _atlimg(d, ".webp")
        if d and d[:8] == b"\x89PNG\r\n\x1a\n":
            return ('<image width="108" height="108" href="data:image/png;base64,%s" xlink:href="data:image/png;'
                    'base64,%s"/>' % ((base64.b64encode(d).decode(),) * 2))
    for _, (t, d) in arsc.values(v[1]):  # a color resource
        if 0x1c <= t <= 0x1f:
            return _layer_svg(z, names, arsc, (t, d, None))
    return None


def render_icon(z, names, arsc, rid):
    """(png, source) for an icon resource without a PNG: WebP bitmap, vector drawable or adaptive icon"""
    files = arsc.files(rid)
    for _, p in files:  # bitmaps (WebP), best density first
        if p in names and not p.endswith(".xml"):
            d = z.read(p)
            if d[:4] == b"RIFF" and d[8:12] == b"WEBP":
                png = _atlimg(d, ".webp")
                if png:
                    return png, p + " (webp)"
    for _, p in files:
        if not (p.endswith(".xml") and p in names):
            continue
        ev, _ = axml(z.read(p))
        root = next((tag for kind, tag, _ in ev if kind == "start"), None)
        if root == "vector":
            r = _vector_svg(z, arsc, p)
            png = r and _atlimg(r[0], ".svg")
            if png:
                return png, p + " (vector)"
        elif root == "adaptive-icon":
            layers = {}
            for kind, tag, at in ev:
                if kind == "start" and tag in ("background", "foreground"):
                    layers[tag] = _layer_svg(z, names, arsc, at.get(A_DRAWABLE) or at.get("drawable"))
            if layers.get("foreground") or layers.get("background"):
                # launchers show the middle 72 of the 108 dp; rounded like the webOS tiles
                svg = ('<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" '
                       'width="72" height="72" viewBox="18 18 72 72"><clipPath id="m"><rect x="18" y="18" '
                       'width="72" height="72" rx="14"/></clipPath><g clip-path="url(#m)">%s%s</g></svg>'
                       % (layers.get("background") or "", layers.get("foreground") or ""))
                png = _atlimg(svg, ".svg")
                if png:
                    return png, p + " (adaptive)"
    return None


def _png(z, path):
    try:
        d = z.read(path)
    except KeyError:
        return None
    return d if d[:8] == b"\x89PNG\r\n\x1a\n" else None


def _icon(z, names, arsc, ref):
    if arsc and ref and ref[0] == 0x01:
        files = arsc.files(ref[1])
        for _, p in files:  # PNGs first, best density first
            d = _png(z, p) if p.endswith(".png") else None
            if d:
                return d, p
        try:  # WebP bitmaps, vector drawables and adaptive icons: rendered with the runtime (atlimg)
            r = render_icon(z, names, arsc, ref[1])
            if r:
                return r
        except Exception as e:  # never fail the install over an icon
            sys.stderr.write("apkinfo: icon render failed: %r\n" % (e,))
        for _, p in files:  # adaptive icon: foreground layer
            if p.endswith(".xml") and p in names:
                try:
                    ev, _ = axml(z.read(p))
                except Exception:
                    continue
                for kind, tag, at in ev:
                    if kind == "start" and tag in ("foreground", "background"):
                        v = at.get(A_DRAWABLE) or at.get("drawable")
                        if v and v[0] == 0x01:
                            for _, fp in arsc.files(v[1]):
                                d = _png(z, fp) if fp.endswith(".png") else None
                                if d:
                                    return d, fp + " (adaptive " + tag + ")"
    best, size = None, 0
    for n in names:
        ln = n.lower()
        if ln.startswith("res/") and ln.endswith(".png") and "ic_launcher" in ln and "background" not in ln:
            s = z.getinfo(n).file_size
            if size < s < 400000:
                best, size = n, s
    if best:
        return z.read(best), best + " (guess)"
    return None, None


if __name__ == "__main__":
    i = info(sys.argv[1])
    png = i.pop("icon_png")
    if len(sys.argv) > 2 and png:
        open(sys.argv[2], "wb").write(png)
    i["icon_bytes"] = len(png) if png else 0
    print(json.dumps(i, indent=1))
