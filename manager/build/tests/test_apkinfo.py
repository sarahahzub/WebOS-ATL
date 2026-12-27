"""Labels and icon files from resources.arsc: every layout of a table, references, damaged tables. No TV required."""
import random
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'manager'))
import apkinfo

NONE, REFERENCE, STRING = 0x00, 0x01, 0x03
DENSE, SPARSE, OFFSET16 = 0, 1, 2
TEXT = ['App', 'Anwendung', 'res/a.png', 'res/b.png', 'res/c.xml', 'Ünï', 'x' * 200]


def chunk(kind, header, body):
    header = struct.pack('<HHI', kind, 8 + len(header), 8 + len(header) + len(body)) + header
    return header + body


def pool(strings, utf8):
    data, offsets = b'', []
    for s in strings:
        offsets.append(len(data))
        if utf8:
            b = s.encode()
            size = lambda n: bytes([n]) if n < 0x80 else bytes([0x80 | n >> 8, n & 0xFF])
            data += size(len(s)) + size(len(b)) + b + b'\0'
        else:
            data += struct.pack('<H', len(s)) + s.encode('utf-16-le') + b'\0\0'
    data += b'\0' * (-len(data) % 4)
    start = 28 + 4 * len(strings)
    header = struct.pack('<5I', len(strings), 0, 0x100 if utf8 else 0, start, 0)
    return chunk(0x0001, header, struct.pack('<%dI' % len(strings), *offsets) + data)


def table(entries, layout=DENSE, compact=False, lang='', density=0, count=8):
    """one configuration of type 1: entries {index: (type, data)}, data None for a bag"""
    data, at = b'', {}
    for i, (kind, value) in sorted(entries.items()):
        at[i] = len(data)
        if value is None:
            data += struct.pack('<HHIII', 16, 1, 0, 0, 0)
        elif compact:
            data += struct.pack('<HHI', i, 0x0008 | kind << 8, value)
        else:
            data += struct.pack('<HHIHBBI', 8, 0, 0, 8, 0, kind, value)
    if layout == SPARSE:
        count = len(at)
        index = b''.join(struct.pack('<HH', i, o // 4) for i, o in at.items())
    elif layout == OFFSET16:
        index = b''.join(struct.pack('<H', at[i] // 4 if i in at else 0xFFFF) for i in range(count))
    else:
        index = b''.join(struct.pack('<I', at.get(i, 0xFFFFFFFF)) for i in range(count))
    config = struct.pack('<IHH2s2sHH', 16, 0, 0, lang.encode(), b'', 0, density)
    header = struct.pack('<BBHII', 1, layout, 0, count, 20 + len(config) + len(index)) + config
    return chunk(0x0201, header, index + data)


def arsc(*tables, utf8=True):
    package = chunk(0x0200, struct.pack('<I', 0x7F) + bytes(276), b''.join(tables))
    body = pool(TEXT, utf8) + package
    return chunk(0x0002, struct.pack('<I', 1), body)


def rid(index):
    return 0x7F010000 | index


label = {0: (STRING, 0), 3: (REFERENCE, rid(0)), 4: (REFERENCE, rid(5)), 5: (REFERENCE, rid(4)), 6: (NONE, None)}
for layout in DENSE, SPARSE, OFFSET16:
    for compact in False, True:
        for utf8 in True, False:
            german = table({0: (STRING, 1)}, layout, compact, lang='de')
            a = apkinfo.Arsc(arsc(table(label, layout, compact), german, utf8=utf8))
            assert a.string(rid(0)) == 'App'
            assert a.string(rid(3)) == 'App'            # a reference
            assert a.string(rid(4)) is None             # references in a circle
            assert a.string(rid(6)) is None             # a bag
            for missing in rid(1), rid(7), rid(8), rid(0xFFFF), 0x7F020000, 0x01010000, 0:
                assert a.string(missing) is None and a.files(missing) == []
            assert list(a.strings) == TEXT
            a = apkinfo.Arsc(arsc(german, table(label, layout, compact), utf8=utf8))
            assert a.string(rid(0)) == 'App'            # not the translation, though it comes first

icon = arsc(table({2: (STRING, 4)}, density=0xFFFE), table({2: (STRING, 2)}, density=160),
            table({2: (STRING, 3)}, density=640), table({2: (STRING, 99)}, density=480))
assert apkinfo.Arsc(icon).files(rid(2)) == [(640, 'res/b.png'), (160, 'res/a.png'), (0xFFFE, 'res/c.xml')]

# a wrong size or count of the strings does not matter for the ones that are there
wrong = bytearray(icon)
struct.pack_into('<I', wrong, 12 + 4, len(icon) * 2)
assert apkinfo.Arsc(bytes(wrong)).strings[0] == 'App'
wrong = bytearray(icon)
struct.pack_into('<I', wrong, 12 + 8, 0x7FFFFFFF)
assert apkinfo.Arsc(bytes(wrong)).files(rid(2))[0] == (640, 'res/b.png')

# damaged tables end in an answer or an error, never in a loop
r = random.Random(1)
for _ in range(4000):
    bad = bytearray(icon)
    for _ in range(r.choice((1, 3, 10))):
        bad[r.randrange(len(bad))] = r.randrange(256)
    try:
        apkinfo.Arsc(bytes(bad[:r.randrange(20, len(bad) + 1)])).files(rid(2))
    except (IndexError, ValueError, struct.error):
        pass
print('resource tables: PASS')
