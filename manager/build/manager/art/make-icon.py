#!/usr/bin/env python3
"""Regenerate icon512.png (README, TV window logo, splash) and icon.png (160x160 webOS launcher icon) from the
shapes in icon.svg: a TV with the Android head on its screen.

Run from manager/build/manager/art/:  python3 make-icon.py   (then python3 make-splash.py for the splash)
Needs: PIL, numpy. Drawn at 4x and scaled down for smooth edges.
"""
import os

import numpy as np
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
S = 4                      # supersampling
N = 512 * S
DY = -20                   # artwork moved up 20 px so the TV and its stand sit in the middle


def p(*v):
    return [x * S for x in v]


def gradient(c0, c1, diagonal):
    yy, xx = np.mgrid[0:N, 0:N].astype(np.float64) / (N - 1)
    t = ((xx + yy) / 2 if diagonal else yy)[..., None]
    c0, c1 = np.array(c0, np.float64), np.array(c1, np.float64)
    return Image.fromarray((c0 + (c1 - c0) * t).astype(np.uint8), "RGB")


def hexc(h):
    return tuple(int(h[i:i + 2], 16) for i in (1, 3, 5))


img = Image.new("RGBA", (N, N), (0, 0, 0, 0))

# background: rounded square, diagonal gradient #1f2a37 -> #0f141b
mask = Image.new("L", (N, N), 0)
ImageDraw.Draw(mask).rounded_rectangle(p(0, 0, 511, 511), radius=112 * S, fill=255)
img.paste(gradient(hexc("#1f2a37"), hexc("#0f141b"), True), (0, 0), mask)

d = ImageDraw.Draw(img)
white, dark, green = hexc("#e8eaf0"), hexc("#0f141b"), hexc("#5cf0a0")

# TV: screen outline (20 px stroke centred on the 356x232 rect) and the stand
d.rounded_rectangle(p(78 - 10, 150 + DY - 10, 434 + 10, 382 + DY + 10), radius=44 * S, fill=white)
d.rounded_rectangle(p(78 + 10, 150 + DY + 10, 434 - 10, 382 + DY - 10), radius=24 * S, fill=(0, 0, 0, 0))
inner = Image.new("L", (N, N), 0)
ImageDraw.Draw(inner).rounded_rectangle(p(78 + 10, 150 + DY + 10, 434 - 10, 382 + DY - 10), radius=24 * S, fill=255)
img.paste(gradient(hexc("#1f2a37"), hexc("#0f141b"), True), (0, 0), inner)
d.rounded_rectangle(p(206, 396 + DY, 306, 412 + DY), radius=8 * S, fill=white)

# Android head: top half of a disc (centre 256,342, r 90), vertical gradient #5cf0a0 -> #2bb86b
head = Image.new("L", (N, N), 0)
ImageDraw.Draw(head).pieslice(p(166, 252 + DY, 346, 432 + DY), 180, 360, fill=255)
yy = np.mgrid[0:N, 0:N][0].astype(np.float64)
t = np.clip((yy - (252 + DY) * S) / (90 * S), 0, 1)[..., None]
c0, c1 = np.array(hexc("#5cf0a0"), np.float64), np.array(hexc("#2bb86b"), np.float64)
img.paste(Image.fromarray((c0 + (c1 - c0) * t).astype(np.uint8), "RGB"), (0, 0), head)
for cx in (216, 296):
    d.ellipse(p(cx - 11, 302 + DY - 11, cx + 11, 302 + DY + 11), fill=dark)
for x0, x1 in ((196, 176), (316, 336)):
    d.line(p(x0, 236 + DY, x1, 204 + DY), fill=green, width=12 * S)
    for x, y in ((x0, 236 + DY), (x1, 204 + DY)):
        d.ellipse(p(x - 6, y - 6, x + 6, y + 6), fill=green)

big = img.resize((512, 512), Image.LANCZOS)
big.save(os.path.join(HERE, "icon512.png"), optimize=True)
img.resize((160, 160), Image.LANCZOS).save(os.path.join(HERE, "icon.png"), optimize=True)
print("icon512.png, icon.png written")
