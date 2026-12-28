"""uicheck.py SHOT TILES: find the 12x12 #123456 marker (the content's top-left), check each TILE's colour"""
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert("RGB"); W, H = im.size; px = im.load()
org = next(((x, y) for y in range(H) for x in range(W) if px[x, y] == (0x12, 0x34, 0x56)), None)
if not org:
    print("FAIL marker not found"); sys.exit(1)
bad = n = 0
for line in open(sys.argv[2]):
    f = line.split()
    if "TILE" not in f: continue
    i = f.index("TILE"); name, x, y, exp = f[i + 1], int(f[i + 2]), int(f[i + 3]), f[i + 4]
    want = tuple(int(exp[k:k + 2], 16) for k in (0, 2, 4))
    got = px[org[0] + x, org[1] + y] if org[0] + x < W and org[1] + y < H else None
    ok = got is not None and all(abs(a - b) <= 6 for a, b in zip(got, want))
    bad += not ok; n += 1
    print("%s %-24s want #%s got %s" % ("PASS" if ok else "FAIL", name, exp, "#%02x%02x%02x" % got if got else "off-screen"))
if not n:
    print("FAIL nothing to check: the app did not run"); sys.exit(1)
print("DONE fail=%d" % bad)
