"""Icon and splash of an app: the same pixels as ever, with the library and without it. No TV or download needed."""
import hashlib
import os
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

BUILD = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(BUILD / 'manager'))
import atlicon as a

SAMPLES = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}


def png(w, h, depth=8, kind=6, interlace=0, trns=None, filters=(0, 1, 2, 3, 4), cut=0):
    """a PNG of noise: any bytes behind a filter byte are a valid row"""
    rnd = random.Random(repr((w, h, depth, kind, interlace)))
    sizes = [(w, h)]
    if interlace:
        steps = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)]
        sizes = [((w - x + dx - 1) // dx, (h - y + dy - 1) // dy) for x, y, dx, dy in steps]
    raw = b''
    for pw, ph in sizes:
        for y in range(ph if pw > 0 else 0):
            raw += bytes([filters[y % len(filters)]]) + rnd.randbytes((pw * depth * SAMPLES[kind] + 7) // 8)
    chunk = lambda t, b: struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, depth, kind, 0, 0, interlace)) +
            (chunk(b'PLTE', rnd.randbytes(3 * min(256, 1 << depth))) if kind == 3 else b'') +
            (chunk(b'tRNS', trns) if trns else b'') +
            chunk(b'IDAT', zlib.compress(raw[:len(raw) - cut])) + chunk(b'IEND', b''))


def pixels(data):
    """the picture, not the file: zlib versions pack differently"""
    w, h, px = a.decode(data)
    return hashlib.sha256(struct.pack('>II', w, h) + px).hexdigest()[:16]


# made with the Python code libatlicon.so was written after
ICONS = {
    'RGBA': (png(192, 192), 'cdf317d7794618a6'),
    'RGB': (png(200, 200, kind=2), 'ce9db5c5c0b59ba1'),
    'RGB with a transparent colour': (png(40, 40, kind=2, trns=bytes(6)), '6d890fdc1b14a713'),
    'palette with transparency': (png(96, 96, kind=3, trns=bytes(range(0, 256, 2))), '863e32d94f1b3f67'),
    'grey, 1 bit': (png(50, 50, 1, 0), 'a18260e128087085'),
    'palette, 4 bits': (png(51, 47, 4, 3), '910b605e6f5a8390'),
    'grey and alpha, 16 bits': (png(60, 60, 16, 4), 'd41ad593f3285b7b'),
    'interlaced': (png(77, 77, interlace=1), 'a537bffcc6dda72f'),
    'interlaced, 2 bits': (png(33, 9, 2, 0, interlace=1), '066642728692f95c'),
    'wide': (png(700, 90), '59569e36c68510ab'),
    'high': (png(11, 320), 'b3f1693a72902a2d'),
    'very wide': (png(3000, 1), '44d52715152e62c6'),
    'one pixel': (png(1, 1), '9d6e15c6b63b9951'),
}
BADGE = png(160, 160)
SPLASHES = {
    'title': ('RGBA', 'Example player', '8daef7564850c581'),
    'no title': ('interlaced', '', '2a001fd693f5f92c'),
    'title too long, characters the font lacks': ('high', '\u4e2d\u6587 ' + 'Wide name ' * 12, 'ce28caff34ff2e74'),
}


def check():
    a._BADGE_ART.clear()
    a._BADGE_ART['src'] = a.decode(BADGE)
    for name, (data, want) in ICONS.items():
        got = pixels(a.badge_icon(a.decode(data)))
        assert got == want, (name, got)
    for name, (icon, title, want) in SPLASHES.items():
        ic, sp = a.wrapper_art(ICONS[icon][0], title=title)
        assert pixels(ic) == ICONS[icon][1]
        got = pixels(sp)
        assert got == want, (name, got)
    font, a._FONT = a._font(), False
    try:
        got = pixels(a.splash(a.decode(ICONS['wide'][0]), title='No font'))
        assert got == NO_FONT, got
    finally:
        a._FONT = font
    said = []
    for bad in (b'no picture', png(9, 9, filters=(0, 7)), png(9, 9, cut=3), png(9, 9, cut=40)):
        assert a.wrapper_art(bad, log=lambda *t: said.append(t)) == (bad, None)
    assert len(said) == 4


NO_FONT = 'e9f1f67ea1e8a4b2'


def main():
    a._LIB = False
    check()
    with tempfile.TemporaryDirectory() as td:
        lib = os.path.join(td, a.LIBRARY)
        subprocess.run([os.environ.get('CC', 'gcc'), '-O2', '-Wall', '-Wextra', '-Werror', '-ffp-contract=off', '-fPIC', '-shared',
                        '-fvisibility=hidden', '-o', lib, str(BUILD.parents[1] / 'native/atlicon/atlicon.c')], check=True)
        # side by side as in the package, imported as the manager does
        shutil.copy(BUILD / 'manager/atlicon.py', td)
        subprocess.run([sys.executable, '-B', '-c', 'import atlicon as a; assert a._native("atlicon_over", bytearray(4), 0, '
                        'bytearray(4), 0, 1) and a.wrapper_art'], cwd=td, check=True)
        assert a.LIBRARY in (BUILD / 'build.sh').read_text()
        import ctypes
        a._LIB = ctypes.CDLL(lib)
        done = []
        call = a._native

        def native(name, *args):
            ok = call(name, *args)
            done.append((name, ok))
            return ok
        a._native = native
        check()
        assert {n for n, ok in done if ok} == {'atlicon_resize', 'atlicon_background', 'atlicon_over', 'atlicon_unfilter'}
        assert {n for n, ok in done if not ok} == {'atlicon_unfilter'}  # the damaged pictures
        # lengths that do not fit: nothing is read or written
        ones = lambda n: bytearray(b'\1' * n)
        for name, args in (
                ('atlicon_resize', (ones(63), 4, 4, ones(16), 2, 2)), ('atlicon_resize', (ones(64), 4, 4, ones(15), 2, 2)),
                ('atlicon_resize', (ones(64), -4, -4, ones(16), 2, 2)), ('atlicon_resize', (ones(64), 4, 4, ones(16), 0, 2)),
                ('atlicon_resize', (ones(4), 1 << 30, 1 << 30, ones(16), 2, 2)),
                ('atlicon_background', (ones(39), 10, 10, 0, 1, 2, 3)), ('atlicon_background', (ones(4), 1, 10, 0, 1, 2, 3)),
                ('atlicon_over', (ones(40), 5, ones(40), 0, 6)), ('atlicon_over', (ones(40), 0, ones(40), 8, 3)),
                ('atlicon_over', (ones(40), -1, ones(40), 0, 2)), ('atlicon_over', (ones(40), 0, ones(40), 0, -1)),
                ('atlicon_unfilter', (ones(40), 0, 4, 10, 4)), ('atlicon_unfilter', (ones(40), 1, 4, 9, 4)),
                ('atlicon_unfilter', (ones(40), 0, 1 << 30, 1 << 30, 4)), ('atlicon_unfilter', (ones(40), -5, 4, 9, 4))):
            assert call(name, *args) is False, (name, args[1:])
            assert all(set(x) == {1} for x in args if isinstance(x, bytearray)), name
    print('PASS icon and splash')


if __name__ == '__main__':
    main()
