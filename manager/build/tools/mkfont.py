#!/usr/bin/env python3
"""mkfont.py FONT.ttf SIZE OUT: a small bitmap font for atlicon's splash text (atlicon runs on the TV with the
Python standard library only, so it cannot rasterize a TTF itself). Needs Pillow; run on a build host.
Glyphs: printable ASCII and Latin-1 letters. Format (all little-endian), zlib-compressed as a whole:
  b"ATLF" u16 version=1, u16 size, i16 ascent, i16 descent, u16 count
  count x [u32 codepoint, i16 advance, i16 x0, i16 y0 (top, from the baseline, down = +), u16 w, u16 h, w*h alpha bytes]
The manager's splash uses DejaVu Sans Bold; so does this (manager/art/splash.png)."""
import struct
import sys
import zlib

from PIL import Image, ImageDraw, ImageFont

ttf, size, out = sys.argv[1], int(sys.argv[2]), sys.argv[3]
f = ImageFont.truetype(ttf, size)
ascent, descent = f.getmetrics()
cps = list(range(0x20, 0x7F)) + [c for c in range(0xA0, 0x100)] + [0x2026, 0x2019, 0x2013, 0x2014]
body = b""
n = 0
for cp in cps:
    ch = chr(cp)
    if f.getmask(ch).size == (0, 0) and cp != 0x20:
        continue
    adv = round(f.getlength(ch))
    x0, y0, x1, y1 = f.getbbox(ch, anchor="ls")  # relative to the baseline start
    w, h = max(0, x1 - x0), max(0, y1 - y0)
    img = Image.new("L", (max(1, w), max(1, h)), 0)
    if w and h:
        ImageDraw.Draw(img).text((-x0, -y0), ch, font=f, fill=255, anchor="ls")
    data = img.tobytes() if w and h else b""
    body += struct.pack("<IhhhHH", cp, adv, x0, y0, w, h) + data
    n += 1
raw = b"ATLF" + struct.pack("<HHhhH", 1, size, ascent, descent, n) + body
open(out, "wb").write(zlib.compress(raw, 9))
print(out, n, "glyphs", len(raw), "->", len(zlib.compress(raw, 9)), "bytes")
