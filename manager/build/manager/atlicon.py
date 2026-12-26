"""atlicon: webOS icon with an Android badge and a launch splash for an ATL wrapper app (Python stdlib only: the TV's
python3 has no imaging library).

  decode(png_bytes)                 -> (width, height, pixels), the picture the next two take
  badge_icon(picture, size=130)     -> PNG bytes: the app icon scaled into size x size, the ATL WebOS icon bottom right
  splash(picture, title=...)        -> PNG bytes: dark full-screen splash, "Starting <title>" on top, the icon in the middle

PNG reader: 8/16-bit grey, grey+alpha, RGB, RGBA, 1/2/4/8-bit palette (tRNS), Adam7 interlace. Anything it can't read
raises ValueError; callers keep the original icon then.

libatlicon.so (native/atlicon) has the loops over many pixels. The Python loops give the same bytes where it does not load.

  python3 atlicon.py icon.png out-icon.png [out-splash.png [title]]
"""
import os
import struct
import sys
import zlib

BG = (0x1B, 0x1D, 0x22)          # appinfo iconColor of the wrappers
BADGE_BG = (0x3D, 0xDC, 0x84)    # Android green (robot head)
BADGE_EDGE = (0xFF, 0xFF, 0xFF)
BADGE_DISC = (0x10, 0x1C, 0x26)  # dark disc behind the robot head (and its eyes)

LIBRARY = "libatlicon.so"        # not atlicon.so: "import atlicon" would take it for the module
_LIB = None


def _native(name, *args):
    """calls a function of LIBRARY (next to this file); bytearrays go as address and length. False: not done"""
    global _LIB
    try:
        import ctypes
        if _LIB is None:
            _LIB = ctypes.CDLL(os.path.join(os.path.dirname(os.path.abspath(__file__)), LIBRARY))
        values = []
        for a in args:
            if isinstance(a, bytearray):
                values += [(ctypes.c_ubyte * len(a)).from_buffer(a), ctypes.c_size_t(len(a))]
            else:
                values.append(a)
        return getattr(_LIB, name)(*values) == 1
    except (ImportError, OSError, AttributeError):
        _LIB = _LIB or False
        return False


# ------------------------------------------------------------------------------------------------------------ PNG
def _paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def _unfilter(raw, w, h, bpp, bits_pp, off=0):
    """undo the PNG row filters of one (sub)image; returns (list of row bytearrays, bytes consumed)"""
    stride = (w * bits_pp + 7) // 8
    if _native("atlicon_unfilter", raw, off, h, stride, bpp):
        return [raw[p + 1:p + 1 + stride] for p in range(off, off + h * (stride + 1), stride + 1)], h * (stride + 1)
    rows, prev = [], bytearray(stride)
    p = off
    for _ in range(h):
        ft = raw[p]
        line = bytearray(raw[p + 1:p + 1 + stride])
        p += 1 + stride
        if ft == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 0xFF
        elif ft == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif ft == 3:
            for i in range(stride):
                left = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif ft == 4:
            for i in range(stride):
                left = line[i - bpp] if i >= bpp else 0
                ul = prev[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + _paeth(left, prev[i], ul)) & 0xFF
        elif ft != 0:
            raise ValueError("bad PNG filter %d" % ft)
        rows.append(line)
        prev = line
    return rows, p - off


def _samples(line, w, depth, n):
    """row bytes -> list of w*n integer samples (8-bit scale for 16-bit; raw values for <8-bit)"""
    if depth == 8:
        return list(line[:w * n])
    if depth == 16:
        return [line[i] for i in range(0, w * n * 2, 2)]
    out, per = [], 8 // depth
    mask = (1 << depth) - 1
    for i in range(w * n):
        b = line[i // per]
        out.append((b >> (8 - depth * (i % per + 1))) & mask)
    return out


def decode(data):
    """PNG bytes -> (w, h, bytearray RGBA, straight alpha)"""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    p, idat, plte, trns = 8, [], None, None
    w = h = depth = ctype = interlace = None
    while p + 8 <= len(data):
        ln, typ = struct.unpack(">I4s", data[p:p + 8])
        body = data[p + 8:p + 8 + ln]
        p += 12 + ln
        if typ == b"IHDR":
            w, h, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
        elif typ == b"PLTE":
            plte = body
        elif typ == b"tRNS":
            trns = body
        elif typ == b"IDAT":
            idat.append(body)
        elif typ == b"IEND":
            break
    if not w or not h or w * h > 4096 * 4096:
        raise ValueError("bad PNG size")
    n = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(ctype)
    if n is None or depth not in (1, 2, 4, 8, 16):
        raise ValueError("unsupported PNG type %s/%s" % (ctype, depth))
    raw = bytearray(zlib.decompress(b"".join(idat)))
    bits_pp = depth * n
    bpp = max(1, bits_pp // 8)
    out = bytearray(w * h * 4)
    grey_scale = 255 // ((1 << depth) - 1) if depth < 8 else 1
    tkey = None
    if trns is not None and ctype in (0, 2):
        vals = struct.unpack(">%dH" % (len(trns) // 2), trns[:len(trns) // 2 * 2])
        tkey = tuple((v >> 8) if depth == 16 else v * grey_scale for v in vals)

    def put(x, y, s, i):
        o = (y * w + x) * 4
        if ctype == 3:
            k = s[i]
            if plte is None or 3 * k + 2 >= len(plte):
                r = g = b = 0
            else:
                r, g, b = plte[3 * k], plte[3 * k + 1], plte[3 * k + 2]
            a = trns[k] if trns is not None and k < len(trns) else 255
        elif ctype == 0:
            v = s[i] * grey_scale
            r = g = b = v
            a = 0 if tkey == (v,) else 255
        elif ctype == 4:
            r = g = b = s[i]
            a = s[i + 1]
        elif ctype == 2:
            r, g, b = s[i], s[i + 1], s[i + 2]
            a = 0 if tkey == (r, g, b) else 255
        else:
            r, g, b, a = s[i], s[i + 1], s[i + 2], s[i + 3]
        out[o], out[o + 1], out[o + 2], out[o + 3] = r, g, b, a

    if interlace == 0:
        rows, _ = _unfilter(raw, w, h, bpp, bits_pp)
        for y, line in enumerate(rows):
            if depth == 8 and ctype in (2, 6) and tkey is None:  # most icons: the row as it is
                o = y * w * 4
                if ctype == 6:
                    out[o:o + w * 4] = line
                else:
                    out[o:o + w * 4] = b"\xff" * (w * 4)
                    for c in range(3):
                        out[o + c:o + w * 4:4] = line[c::3]
                continue
            s = _samples(line, w, depth, n)
            for x in range(w):
                put(x, y, s, x * n)
    else:
        passes = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)]
        off = 0
        for x0, y0, dx, dy in passes:
            pw, ph = (w - x0 + dx - 1) // dx, (h - y0 + dy - 1) // dy
            if pw <= 0 or ph <= 0:
                continue
            rows, used = _unfilter(raw, pw, ph, bpp, bits_pp, off)
            off += used
            for j, line in enumerate(rows):
                s = _samples(line, pw, depth, n)
                for i in range(pw):
                    put(x0 + i * dx, y0 + j * dy, s, i * n)
    return w, h, out


def encode(w, h, rgba, rows=None):
    """RGBA (straight alpha) -> PNG bytes; rows: optional, ready row bytes from top to bottom (without filter byte)"""
    def chunk(t, b):
        return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xFFFFFFFF)
    if rows is None:
        rows = [bytes(rgba[y * w * 4:(y + 1) * w * 4]) for y in range(h)]
    comp = zlib.compressobj(6)
    z = b"".join(comp.compress(b"\x00" + r) for r in rows) + comp.flush()
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", z) + chunk(b"IEND", b""))


# ------------------------------------------------------------------------------------------------------- drawing
def _premul(px):
    out = list(px)
    for i in range(0, len(out), 4):
        a = out[i + 3]
        if a != 255:
            out[i] = out[i] * a // 255
            out[i + 1] = out[i + 1] * a // 255
            out[i + 2] = out[i + 2] * a // 255
    return out


def resize(w, h, rgba, dw, dh):
    """area average (down) / bilinear (up) on premultiplied values -> straight RGBA bytearray dw x dh"""
    out = bytearray(dw * dh * 4)
    if _native("atlicon_resize", rgba, w, h, out, dw, dh):
        return out
    src = _premul(rgba)
    sx, sy = w / dw, h / dh
    for y in range(dh):
        fy0, fy1 = y * sy, (y + 1) * sy
        for x in range(dw):
            fx0, fx1 = x * sx, (x + 1) * sx
            acc = [0.0, 0.0, 0.0, 0.0]
            if sx <= 1 and sy <= 1:  # upscale: bilinear at the centre
                cx, cy = (x + 0.5) * sx - 0.5, (y + 0.5) * sy - 0.5
                x0, y0 = max(0, int(cx)), max(0, int(cy))
                x1, y1 = min(w - 1, x0 + 1), min(h - 1, y0 + 1)
                tx, ty = min(1.0, max(0.0, cx - x0)), min(1.0, max(0.0, cy - y0))
                for (xx, yy, wt) in ((x0, y0, (1 - tx) * (1 - ty)), (x1, y0, tx * (1 - ty)),
                                     (x0, y1, (1 - tx) * ty), (x1, y1, tx * ty)):
                    o = (yy * w + xx) * 4
                    for c in range(4):
                        acc[c] += src[o + c] * wt
                tot = 1.0
            else:
                tot = 0.0
                for yy in range(int(fy0), min(h, int(fy1 + 0.999999))):
                    wy = min(fy1, yy + 1) - max(fy0, yy)
                    if wy <= 0:
                        continue
                    for xx in range(int(fx0), min(w, int(fx1 + 0.999999))):
                        wx = min(fx1, xx + 1) - max(fx0, xx)
                        if wx <= 0:
                            continue
                        wt = wx * wy
                        o = (yy * w + xx) * 4
                        acc[0] += src[o] * wt
                        acc[1] += src[o + 1] * wt
                        acc[2] += src[o + 2] * wt
                        acc[3] += src[o + 3] * wt
                        tot += wt
                tot = tot or 1.0
            a = acc[3] / tot
            o = (y * dw + x) * 4
            if a > 0.5:
                out[o] = min(255, int(acc[0] / tot * 255 / a + 0.5))
                out[o + 1] = min(255, int(acc[1] / tot * 255 / a + 0.5))
                out[o + 2] = min(255, int(acc[2] / tot * 255 / a + 0.5))
                out[o + 3] = min(255, int(a + 0.5))
    return out


def _over(img, w, x, y, rgb, cov):
    """source-over a colour with coverage cov (0..1) at (x, y) of straight-alpha RGBA img"""
    if cov <= 0:
        return
    o = (y * w + x) * 4
    da = img[o + 3] / 255.0
    sa = min(1.0, cov)
    oa = sa + da * (1 - sa)
    if oa <= 0:
        return
    for c in range(3):
        img[o + c] = int((rgb[c] * sa + img[o + c] * da * (1 - sa)) / oa + 0.5)
    img[o + 3] = int(oa * 255 + 0.5)


def _bot(x, y, m):
    """inside test for the Android robot head in a 1 x 0.72 box (y down), grown by margin m: a half disc, two antennae
    (round-capped lines), two eyes (returned as 2 = eye, 1 = head, 0 = outside)"""
    cx, cy, r = 0.5, 0.70, 0.40
    head = y <= cy + m and (x - cx) ** 2 + (y - cy) ** 2 <= (r + m) ** 2 and y >= cy - r - m
    if not head:
        for sx in (-1, 1):  # antenna from the head's rim at 35 degrees from vertical, outwards and up
            x0, y0 = cx + sx * 0.20, cy - 0.33
            x1, y1 = cx + sx * 0.31, cy - 0.53
            dx, dy = x1 - x0, y1 - y0
            t = max(0.0, min(1.0, ((x - x0) * dx + (y - y0) * dy) / (dx * dx + dy * dy)))
            px, py = x0 + t * dx, y0 + t * dy
            if (x - px) ** 2 + (y - py) ** 2 <= (0.035 + m) ** 2:
                return 1
        return 0
    if m <= 0:
        for sx in (-1, 1):
            if (x - (cx + sx * 0.17)) ** 2 + (y - (cy - 0.16)) ** 2 <= 0.045 ** 2:
                return 2
    return 1


_BADGE_ART = {}


def _manager_icon():
    """the ATL WebOS manager's own launcher icon (icon.png, 160 x 160, next to bin/), decoded once; None if missing"""
    if "src" not in _BADGE_ART:
        here = os.path.dirname(os.path.abspath(__file__))
        _BADGE_ART["src"] = None
        for p in (os.path.join(os.path.dirname(here), "icon.png"), os.path.join(here, "logo.png")):
            try:
                with open(p, "rb") as f:
                    _BADGE_ART["src"] = decode(f.read())
                break
            except (OSError, ValueError):
                continue
    return _BADGE_ART["src"]


def draw_badge(img, w, h):
    """ATL badge of a w x h straight-alpha RGBA image (in place): the manager's own icon (its rounded square, TV and
    Android head), about 20 % of the icon width, in the bottom-right corner. Falls back to the drawn disc badge when
    the manager icon cannot be read."""
    src = _manager_icon()
    if not src:
        return _draw_disc_badge(img, w, h)
    d = max(11, int(round(w * 0.198)))           # 10 % larger than the old 18 % disc
    key = ("art", d)
    if key not in _BADGE_ART:
        sw, sh, spx = src
        _BADGE_ART[key] = resize(sw, sh, spx, d, d)
    art = _BADGE_ART[key]
    x0 = int(round(w - w * 0.015 - d))           # 1.5 % from the right, 3 % from the bottom, as before
    y0 = int(round(h - h * 0.03 - d))
    for y in range(d):
        py = y0 + y
        if py < 0 or py >= h:
            continue
        for x in range(d):
            px = x0 + x
            if px < 0 or px >= w:
                continue
            o = (y * d + x) * 4
            a = art[o + 3]
            if a:
                _over(img, w, px, py, (art[o], art[o + 1], art[o + 2]), a / 255.0)


def _draw_disc_badge(img, w, h):
    """Android badge of a w x h straight-alpha RGBA image (in place): a dark disc with a thin white ring, ~18 % of the
    icon width, tucked into the bottom-right corner, with the Android robot head (Android green, dark eyes) inside.
    The disc keeps the head readable on any icon colour; the rest of the app's icon stays visible."""
    d = max(10.0, w * 0.18)                      # disc diameter
    r = d / 2
    ring = max(1.0, d * 0.043)                   # white ring
    cx, cy = w - w * 0.015 - r, h - h * 0.03 - r  # 1.5 % from the right, 3 % from the bottom
    bw = d * 0.62                                # robot head box (1 x 0.72 units, visible part y 0.14..0.70)
    bx0, by0 = cx - bw / 2, cy - bw * 0.42
    ss = 4
    for py in range(max(0, int(cy - r) - 1), min(h, int(cy + r) + 2)):
        for px in range(max(0, int(cx - r) - 1), min(w, int(cx + r) + 2)):
            n_ring = n_disc = n_head = n_eye = 0
            for j in range(ss):
                for i in range(ss):
                    fx, fy = px + (i + 0.5) / ss, py + (j + 0.5) / ss
                    dd = (fx - cx) ** 2 + (fy - cy) ** 2
                    if dd > r * r:
                        continue
                    n_ring += 1
                    if dd > (r - ring) ** 2:
                        continue
                    n_disc += 1
                    k = _bot((fx - bx0) / bw, (fy - by0) / bw, 0)
                    if k == 1:
                        n_head += 1
                    elif k == 2:
                        n_eye += 1
            t = float(ss * ss)
            _over(img, w, px, py, BADGE_EDGE, n_ring / t)
            _over(img, w, px, py, BADGE_DISC, n_disc / t)
            _over(img, w, px, py, BADGE_BG, (n_head + n_eye) / t)
            _over(img, w, px, py, BADGE_DISC, n_eye / t)


def _fit(picture, size, pad):
    """trim nothing, scale into size x size keeping aspect, centred, `pad` pixels of margin"""
    w, h, px = picture
    inner = size - 2 * pad
    if w >= h:
        dw, dh = inner, max(1, round(inner * h / w))
    else:
        dw, dh = max(1, round(inner * w / h)), inner
    sm = resize(w, h, px, dw, dh)
    out = bytearray(size * size * 4)
    ox, oy = (size - dw) // 2, (size - dh) // 2
    for y in range(dh):
        o = ((oy + y) * size + ox) * 4
        out[o:o + dw * 4] = sm[y * dw * 4:(y + 1) * dw * 4]
    return out


def badge_icon(picture, size=130):
    img = _fit(picture, size, 0)
    draw_badge(img, size, size)
    return encode(size, size, img)


_FONT = None


def _font():
    """the bitmap font next to this file (atlfont.dat, tools/mkfont.py: DejaVu Sans Bold 64 px), or None"""
    global _FONT
    if _FONT is None:
        import os
        import struct
        import zlib
        try:
            raw = zlib.decompress(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "atlfont.dat"),
                                       "rb").read())
            if raw[:4] != b"ATLF":
                raise ValueError("not an ATL font")
            _v, size, asc, desc, n = struct.unpack_from("<HHhhH", raw, 4)
            o, glyphs = 14, {}
            for _ in range(n):
                cp, adv, x0, y0, gw, gh = struct.unpack_from("<IhhhHH", raw, o)
                o += 14  # struct.calcsize("<IhhhHH")
                glyphs[cp] = (adv, x0, y0, gw, gh, raw[o:o + gw * gh])
                o += gw * gh
            _FONT = (size, asc, desc, glyphs)
        except Exception:
            _FONT = False
    return _FONT or None


def text_width(text):
    f = _font()
    if not f:
        return 0
    g = f[3]
    return sum(g.get(ord(c), g.get(0x3F))[0] for c in text)


def fit_text(text, maxw):
    """text, shortened with an ellipsis until it is at most maxw px wide; characters the font lacks become ?"""
    f = _font()
    if not f:
        return text
    t = "".join(c if ord(c) in f[3] else "?" for c in text)
    if text_width(t) <= maxw:
        return t
    while t and text_width(t + "\u2026") > maxw:
        t = t[:-1]
    return t.rstrip() + "\u2026"


def text_rows(text, h, baseline):
    """the first row draw_text draws in, and the one after the last"""
    g = _font()[3]
    boxes = [g.get(ord(c), g.get(0x3F)) for c in text]
    top = max(0, min(baseline + b[2] for b in boxes))
    return top, max(top, min(h, max(baseline + b[2] + b[4] for b in boxes)))


def draw_text(img, w, h, text, cx, baseline, rgb):
    """text centred on cx with its baseline at `baseline`, alpha-blended into the RGBA image"""
    f = _font()
    if not f:
        return
    g = f[3]
    x = cx - text_width(text) // 2
    for c in text:
        adv, x0, y0, gw, gh, a = g.get(ord(c), g.get(0x3F))
        for yy in range(gh):
            py = baseline + y0 + yy
            if not 0 <= py < h:
                continue
            row = a[yy * gw:(yy + 1) * gw]
            for xx in range(gw):
                cov = row[xx]
                if not cov:
                    continue
                px = x + x0 + xx
                if 0 <= px < w:
                    o = (py * w + px) * 4
                    for k in range(3):
                        img[o + k] = (rgb[k] * cov + img[o + k] * (255 - cov)) // 255
        x += adv


TEXT = (0xE8, 0xEA, 0xF0)  # the manager splash's text colour


def _background(w, h, y):
    """row y: BG, a little lighter towards the middle (the manager splash's vignette)"""
    row = bytearray(w * 4)
    if _native("atlicon_background", row, w, h, y, *BG):
        return row
    cx, cy = w // 2, h // 2
    dy = (y - cy) / float(cy)
    for x in range(0, w, 8):
        dx = (x - cx) / float(cx)
        k = max(0.0, 1.0 - (dx * dx * 0.6 + dy * dy))
        px = bytes((min(255, int(BG[0] + 10 * k)), min(255, int(BG[1] + 12 * k)), min(255, int(BG[2] + 16 * k)),
                    255)) * 8
        row[x * 4:(x + 8) * 4] = px[:(min(8, w - x)) * 4]
    return row


def _put(row, to, img, start, n):
    """n pixels of img from pixel `start` on, over the opaque row from pixel `to` on"""
    if _native("atlicon_over", row, to, img, start, n):
        return
    for i in range(n):
        s, o = (start + i) * 4, (to + i) * 4
        a = img[s + 3]
        if a:
            for k in range(3):
                row[o + k] = (img[s + k] * a + row[o + k] * (255 - a)) // 255


def splash(picture, w=1920, h=1080, icon=300, title=None, badge=True):
    """full-screen launch splash, in the manager's style: dark background with a soft light in the middle,
    "Starting <title>" in big letters at the top, the app icon (from the APK's PNG, with the ATL badge) in the middle.
    Made row by row: the whole picture would take 8 MB."""
    sm = _fit(picture, icon, 0)
    if badge:
        draw_badge(sm, icon, icon)
    ox, oy = (w - icon) // 2, (h - icon) // 2 + 40

    def row(y):
        r = _background(w, h, y)
        if oy <= y < oy + icon:
            _put(r, ox, sm, (y - oy) * icon, icon)
        return r

    top = end = 0
    if title is not None and _font():
        text, line = fit_text("Starting " + title if title else "Starting", w - 240), oy - 110
        top, end = text_rows(text, h, line)
        band = bytearray().join(row(y) for y in range(top, end))
        draw_text(band, w, end - top, text, w // 2, line - top, TEXT)
    return encode(w, h, None, (band[(y - top) * w * 4:(y - top + 1) * w * 4] if top <= y < end else row(y)
                               for y in range(h)))


# ------------------------------------------------------------------------------------------- wrapper integration
def wrapper_art(icon_png, badge=True, want_splash=True, log=None, title=None):
    """(icon.png bytes, splash.png bytes or None) for a wrapper app; never raises (falls back to the plain icon)"""
    ic, sp = icon_png, None
    try:
        picture = decode(icon_png)
    except Exception as e:  # unreadable PNG: keep the APK's icon as it is
        if log:
            log("atlicon: no badge, no splash:", repr(e))
        return ic, sp
    if badge:
        try:
            ic = badge_icon(picture)
        except Exception as e:
            if log:
                log("atlicon: no badge:", repr(e))
    if want_splash:
        try:
            sp = splash(picture, title=title if title is not None else "", badge=badge)
        except Exception as e:
            if log:
                log("atlicon: no splash:", repr(e))
    return ic, sp


def appinfo_splash(info, has_splash):
    """webOS shows splashBackground (full screen) from the launch until the app's first window: the launch looks
    instant while ATL starts. Without a splash the old behaviour (noSplashOnLaunch)."""
    if has_splash:
        info["noSplashOnLaunch"] = False
        info["splashBackground"] = "splash.png"
    else:
        info["noSplashOnLaunch"] = True
        info.pop("splashBackground", None)
    return info

if __name__ == "__main__":
    src = decode(open(sys.argv[1], "rb").read())
    open(sys.argv[2], "wb").write(badge_icon(src))
    if len(sys.argv) > 3:
        open(sys.argv[3], "wb").write(splash(src, title=sys.argv[4] if len(sys.argv) > 4 else ""))
