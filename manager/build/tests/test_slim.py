"""slim.py: what a program or library sees must be the same before and after."""
import io
from pathlib import Path
import struct
import sys
import tempfile
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import slim


def elf(segments, sections, body, align=0x10000):
    """A 32-bit ARM library: segments (offset, address, file size, memory size), sections (type, address, offset, size)."""
    programs = b"".join(struct.pack("<8I", 1, off, addr, addr, size, mem, 5, align) for off, addr, size, mem in segments)
    table = b"".join(struct.pack("<10I", 0, kind, 0, addr, off, size, 0, 0, 4, 0) for kind, addr, off, size in sections)
    head = b"\x7fELF\x01\x01\x01" + bytes(9) + struct.pack("<HHIIIIIHHHHHH", 3, 40, 1, 0, 52, len(body), 0, 52, 32,
                                                         len(segments), 40, len(sections), 0)
    return head + programs + body[52 + len(programs):] + table


def memory(data):
    """address -> bytes, as the loader maps the segments, without the ELF and program headers (file offsets)"""
    ph, = struct.unpack_from("<I", data, 28)
    count, = struct.unpack_from("<H", data, 44)
    out = {}
    for i in range(count):
        kind, off, addr, _, size, mem, _, align = struct.unpack_from("<8I", data, ph + 32 * i)
        assert (off - addr) % align == 0
        skip = max(0, ph + 32 * count - off)
        out[addr] = (data[off + skip:off + size], mem)
    return out


def library(gap=b"\0"):
    first, second = bytes(range(256)) * 20, b"data" * 300
    body = bytearray(0x20000 + len(second) + 3)
    body[:len(first)] = first
    body[len(first):0x20000] = gap * (0x20000 - len(first))
    body[0x20000:0x20000 + len(second)] = second
    segments = [(0, 0, len(first), len(first)), (0x20000, 0x30000, len(second), 9000)]
    sections = [(0, 0, 0, 0), (1, 256, 256, 1000), (1, 0x30000, 0x20000, len(second)), (3, 0, 0x20000 + len(second), 3)]
    return segments, sections, bytes(body)


with tempfile.TemporaryDirectory() as td:
    root = Path(td)

    # Gaps: same memory, same section contents, a smaller file, and a second run changes nothing.
    (root / "lib").mkdir()
    lib = root / "lib/libone.so"
    original = elf(*library())
    lib.write_bytes(original)
    lib.chmod(0o755)
    kept = root / "lib/libpython.so"
    kept.write_bytes(original)
    (root / "lib/link.so").symlink_to("libone.so")
    (root / "keep").write_text(f"{kept}\n")
    count, removed = slim.gaps(root / "keep", [root / "lib"])
    small = lib.read_bytes()
    assert count == 1 and removed == len(original) - len(small) and removed > 0x18000
    assert memory(small) == memory(original)
    assert lib.stat().st_mode & 0o777 == 0o755 and (root / "lib/link.so").is_symlink()
    assert kept.read_bytes() == original
    sh, = struct.unpack_from("<I", small, 32)
    data = library()[2]
    for i, (_, _, off, size) in enumerate(library()[1]):
        if size:
            new, = struct.unpack_from("<I", small, sh + 40 * i + 16)
            assert small[new:new + size] == original[off:off + size]
    assert slim.close_gaps(lib) == 0 and lib.read_bytes() == small

    # Left alone: a gap that holds something, files with 4 KB segments (ART's .oat), other files.
    for name, content in (("used.so", elf(*library(b"x"))), ("boot.oat", elf(*library(), align=0x1000)),
                          ("text", b"not a library")):
        path = root / name
        path.write_bytes(content)
        assert slim.close_gaps(path) == 0 and path.read_bytes() == content

    # Zip: stored entries on 4 bytes, everything else as it was.
    apk = root / "framework-res.apk"
    with zipfile.ZipFile(apk, "w") as z:
        z.writestr("a", b"1")
        z.writestr(zipfile.ZipInfo("res/xml/packed.xml", (2020, 1, 2, 3, 4, 6)), b"packed" * 50, zipfile.ZIP_DEFLATED)
        z.writestr("resources.arsc", b"table" * 100)
        z.writestr("res/b.png", b"png")
    with zipfile.ZipFile(apk) as z:
        before = [(e.filename, e.CRC, e.compress_type, e.date_time) for e in z.infolist()]
    assert slim.align(apk) > 0
    raw = apk.read_bytes()
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        assert [(e.filename, e.CRC, e.compress_type, e.date_time) for e in z.infolist()] == before
        assert z.read("resources.arsc") == b"table" * 100 and z.read("res/xml/packed.xml") == b"packed" * 50
        for e in z.infolist():
            name, extra = struct.unpack_from("<HH", raw, e.header_offset + 26)
            assert e.compress_type or (e.header_offset + 30 + name + extra) % 4 == 0
    assert slim.align(apk) == 0

    # A jar's dex uncompressed on 4 bytes, everything else as it was.
    # Java's tools write the sizes behind the content, as zipfile does into a stream.
    class Stream(io.BytesIO):
        def seekable(self):
            return False

        def seek(self, *args):
            raise io.UnsupportedOperation

    jar, stream = root / "api-impl.jar", Stream()
    with zipfile.ZipFile(stream, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("META-INF/MANIFEST.MF", b"Manifest-Version: 1.0\n" * 5)
        z.writestr(zipfile.ZipInfo("classes.dex", (2020, 1, 2, 3, 4, 6)), b"dex\n035\0" * 99, zipfile.ZIP_DEFLATED)
        z.writestr("classes2.dex", b"dex\n035\0" * 50 + b"odd")
        z.writestr("res/classes.dex.txt", b"text" * 50)
    jar.write_bytes(stream.getvalue())
    assert jar.read_bytes()[6] & 8
    with zipfile.ZipFile(jar) as z:
        before = [(e.filename, e.CRC, e.file_size, e.date_time) for e in z.infolist()]
    assert slim.align(jar, slim.DEX) == 2
    raw = jar.read_bytes()
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        assert z.testzip() is None
        assert [(e.filename, e.CRC, e.file_size, e.date_time) for e in z.infolist()] == before
        for e in z.infolist():
            name, extra = struct.unpack_from("<HH", raw, e.header_offset + 26)
            dex = e.filename in ("classes.dex", "classes2.dex")
            assert (e.compress_type == zipfile.ZIP_STORED) == dex
            assert not dex or (e.header_offset + 30 + name + extra) % 4 == 0
            assert not e.flag_bits & 8 and not raw[e.header_offset + 6] & 8
            assert raw[e.header_offset + 14:e.header_offset + 26] == struct.pack("<III", e.CRC, e.compress_size, e.file_size)
    assert slim.align(jar, slim.DEX) == 0

    # ICU: the kept items under their names, in order, on 16 bytes.
    items = {"brkitr/thaidict.dict": b"words" * 9, "brkitr/word.brk": b"rules", "coll/de.res": b"de", "coll/root.res": b"root",
             "de.res": b"locale" * 5, "rbnf/en.res": b"spell", "translit/el.res": b"greek", "unit/en.res": b"metre",
             "unit/res_index.res": b"index"}
    names, bodies, places = b"", b"", []
    table = 4 + 8 * len(items)
    start = (table + sum(len("icudt76l/" + n) + 1 for n in items) + 15) // 16 * 16
    for name, item in items.items():
        bodies += bytes(-len(bodies) % 16)
        places.append((table + len(names), start + len(bodies)))
        names += ("icudt76l/" + name).encode() + b"\0"
        bodies += item
    toc = struct.pack("<I", len(items)) + b"".join(struct.pack("<II", *p) for p in places) + names
    header = struct.pack("<HBB", 32, 0xDA, 0x27) + bytes(8) + b"CmnD" + bytes(16)
    package = header + toc + bytes(start - len(toc)) + bodies
    body = bytes(256) + package
    source, out = root / "libicudata.so.76", root / "icudt.dat"
    source.write_bytes(elf([(0, 0, len(body), len(body))], [(0, 0, 0, 0), (1, 256, 256, len(package))], body))
    assert slim.icu(source, out) == (9, 4)
    new = out.read_bytes()
    assert new[:32] == header
    count, = struct.unpack_from("<I", new, 32)
    got = {}
    for i in range(count):
        name_at, item_at = struct.unpack_from("<II", new, 36 + 8 * i)
        assert item_at % 16 == 0
        name = new[32 + name_at:new.index(b"\0", 32 + name_at)].decode()
        got[name] = new[32 + item_at:]
    assert list(got) == ["icudt76l/" + n for n in ("brkitr/word.brk", "coll/root.res", "de.res", "unit/res_index.res")]
    for name, rest in got.items():
        assert rest.startswith(items[name.partition("/")[2]])

print("slim.py tests passed")
