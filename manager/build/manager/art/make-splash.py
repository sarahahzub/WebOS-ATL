#!/usr/bin/env python3
"""Regenerate splash.png (1920x1080) from icon512.png + the tagline.

Run from manager/build/manager/art/:  python3 make-splash.py  (after make-icon.py)
Needs: PIL, numpy, DejaVuSans-Bold.ttf.
The splash is the webOS launch screen for io.github.sarahahzub.webosatl: build.sh copies
art/splash.png -> $S/splash.png and mkipk.py sets noSplashOnLaunch=False.
Layout (must match splash.svg): 420x420 manager icon centred at (750, 220),
tagline in 68pt bold below it.
"""
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
W, H = 1920, 1080
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"

# radial gradient matching splash.svg: cx .5 cy .42 r .75 (objectBoundingBox)
c0 = np.array([0x1D, 0x27, 0x33], dtype=np.float64)
c1 = np.array([0x0B, 0x0F, 0x14], dtype=np.float64)
yy, xx = np.mgrid[0:H, 0:W].astype(np.float64)
d = np.sqrt(((xx / W - 0.5) / 0.75) ** 2 + ((yy / H - 0.42) / 0.75) ** 2)
d = np.clip(d, 0, 1)[..., None]
img = Image.fromarray((c0 + (c1 - c0) * d).astype(np.uint8), "RGB")

# manager icon: icon512.png is the same artwork as the 160px launcher icon
icon = Image.open(os.path.join(HERE, "icon512.png")).convert("RGBA")
icon = icon.resize((420, 420), Image.LANCZOS)
img.paste(icon, (750, 220), icon)

draw = ImageDraw.Draw(img)
text = "Run Android Apps On WebOS TV"
size = 68
font = ImageFont.truetype(FONT, size)
while True:
    bbox = draw.textbbox((0, 0), text, font=font)
    if bbox[2] - bbox[0] <= 1650 or size <= 40:
        break
    size -= 2
    font = ImageFont.truetype(FONT, size)
bbox = draw.textbbox((0, 0), text, font=font)
w = bbox[2] - bbox[0]
draw.text(((W - w) / 2 - bbox[0], 780 - bbox[1]), text, font=font, fill="#e8eaf0")
img.save(os.path.join(HERE, "splash.png"))
print("splash.png: icon 420x420 at (750,220), tagline %dpt, %dpx wide" % (size, w))
