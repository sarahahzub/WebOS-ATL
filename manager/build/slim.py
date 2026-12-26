#!/usr/bin/env python3
"""slim.py: make a staged runtime smaller without changing what it does. Used by build.sh.

  slim.py align ZIP...        stored entries start on 4 bytes, as zipalign does. Android maps an aligned resource
                              table; ATL copies one that is not, once for each resource manager of an app.
  slim.py store JAR...        classes*.dex uncompressed on 4 bytes, so ART maps it from the jar. dex2oat writes a full copy
                              of compressed dex into the .vdex next to its output, and the code is there twice.
  slim.py gaps KEEP DIR...    close the 64 KB gaps between the segments of 32-bit ARM libraries (webOS has 4 KB
                              pages). KEEP lists files that must stay as they are, one path per line.
  slim.py icu LIBRARY DATA    write the ICU data package in LIBRARY to DATA without the items the runtime has no
                              code for.
"""
import os
from pathlib import Path
import re
import struct
import sys
import zipfile
import zlib

DEX = re.compile(r"classes\d*\.dex")
PAGE = 4096
PT_LOAD = 1


def align(path, store=None):
    """Rewrite a zip with the same entries in the same order. Returns the number of entries moved into place. Compressed
    entries whose names match store are uncompressed."""
    raw = path.read_bytes()
    with zipfile.ZipFile(path) as z:
        entries, pos = z.infolist(), z.start_dir
    out, directory, moved = bytearray(), bytearray(), 0
    for entry in entries:
        start = entry.header_offset
        header = bytearray(raw[start:start + 30])
        flags, = struct.unpack_from("<H", header, 6)
        name_len, extra_len = struct.unpack_from("<HH", header, 26)
        name = raw[start + 30:start + 30 + name_len]
        extra = raw[start + 30 + name_len:start + 30 + name_len + extra_len]
        body = start + 30 + name_len + extra_len
        content = raw[body:body + entry.compress_size]
        record_len = 46 + sum(struct.unpack_from("<HHH", raw, pos + 28))
        record = bytearray(raw[pos:pos + record_len])
        if flags & 8:  # CRC and sizes behind the content; the directory has them too
            struct.pack_into("<H", header, 6, flags & ~8)
            struct.pack_into("<III", header, 14, entry.CRC, entry.compress_size, entry.file_size)
            struct.pack_into("<H", record, 8, struct.unpack_from("<H", record, 8)[0] & ~8)
        unpack = bool(store and entry.compress_type == zipfile.ZIP_DEFLATED and store.fullmatch(entry.filename))
        if unpack:
            content = zlib.decompress(content, -15)
            struct.pack_into("<H", header, 8, zipfile.ZIP_STORED)
            struct.pack_into("<I", header, 18, len(content))
            struct.pack_into("<H", record, 10, zipfile.ZIP_STORED)
            struct.pack_into("<I", record, 20, len(content))
        if unpack or entry.compress_type == zipfile.ZIP_STORED:
            moved += unpack or body % 4 != 0
            extra = bytes(-(len(out) + 30 + name_len) % 4)
        struct.pack_into("<H", header, 28, len(extra))
        struct.pack_into("<I", record, 42, len(out))
        directory += record
        pos += record_len
        out += header + name + extra + content
    end = struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, len(entries), len(entries), len(directory), len(out), 0)
    replace(path, bytes(out + directory + end))
    with zipfile.ZipFile(path) as z:
        if z.testzip() or [(e.filename, e.CRC) for e in z.infolist()] != [(e.filename, e.CRC) for e in entries]:
            raise ValueError(f"{path}: entries changed")
    return moved


def replace(path, data):
    """Write a new file in its place, never into one that is linked elsewhere."""
    new = path.with_name(path.name + ".new")
    new.write_bytes(data)
    new.chmod(path.stat().st_mode & 0o7777)
    new.rename(path)


def close_gaps(path):
    """Returns the bytes removed. Addresses do not change, only the places in the file."""
    data = path.read_bytes()
    if data[:6] != b"\x7fELF\x01\x01":
        return 0
    ph_off, sh_off = struct.unpack_from("<II", data, 28)
    ph_size, ph_count, sh_size, sh_count = struct.unpack_from("<HHHH", data, 42)
    programs = [list(struct.unpack_from("<8I", data, ph_off + i * ph_size)) for i in range(ph_count)]
    sections = [list(struct.unpack_from("<10I", data, sh_off + i * sh_size)) for i in range(sh_count)]
    loads = sorted((p for p in programs if p[0] == PT_LOAD), key=lambda p: p[1])
    if all(p[7] <= PAGE for p in loads):  # also ART's .oat files, which must not change
        return 0
    cuts = []  # start, end
    for this, following in zip(loads, loads[1:]):
        end = this[1] + this[4]
        spare = (following[1] - end) // PAGE * PAGE
        if spare > 0 and not data[end:following[1]].strip(b"\0"):
            cuts.append((following[1] - spare, following[1]))
    if not cuts:
        return 0

    def moved(offset):
        return offset - sum(end - start for start, end in cuts if offset >= end)

    out, pos = bytearray(), 0
    for start, end in cuts:
        out += data[pos:start]
        pos = end
    out += data[pos:]
    new_ph, new_sh = moved(ph_off), moved(sh_off)
    for p in programs:
        p[1] = moved(p[1])
        if p[0] == PT_LOAD:
            p[7] = PAGE
            if p[1] % PAGE != p[2] % PAGE:
                raise ValueError(f"{path}: segment off its page")
    if sh_count:
        for s in sections:
            s[4] = moved(s[4])
        pad = -new_sh % 4
        if pad:
            out[new_sh:new_sh] = bytes(pad)
            for s in sections:
                s[4] += pad if s[4] >= new_sh else 0
            new_sh += pad
    struct.pack_into("<II", out, 28, new_ph, new_sh)
    for i, p in enumerate(programs):
        struct.pack_into("<8I", out, new_ph + i * ph_size, *p)
    for i, s in enumerate(sections):
        struct.pack_into("<10I", out, new_sh + i * sh_size, *s)
    replace(path, bytes(out))
    return len(data) - len(out)


def gaps(keep, roots):
    kept = {Path(line).resolve() for line in Path(keep).read_text().split("\n") if line}
    removed = count = 0
    for root in roots:
        for directory, _, names in os.walk(root):
            for name in names:
                path = Path(directory, name)
                if path.is_symlink() or not path.is_file() or path.resolve() in kept:
                    continue
                n = close_gaps(path)
                removed += n
                count += n > 0
    return count, removed


def icu_unused(name):
    """Items only code the runtime does not have reads: dictionaries for words without spaces (BreakIterator),
    Transliterator, measure units, spelled-out numbers and the locales' sort orders (Collator). Java has its own ICU
    data. Lists of locales and the root sort order stay."""
    if name.endswith(".dict"):
        return True
    folder, _, item = name.rpartition("/")
    if folder in ("translit", "unit", "rbnf"):
        return item != "res_index.res"
    return folder == "coll" and item not in ("res_index.res", "root.res", "ucadata.icu")


def icu(library, output):
    data = Path(library).read_bytes()
    start = data.index(b"CmnD") - 12
    header, = struct.unpack_from("<H", data, start)
    toc = start + header
    count, = struct.unpack_from("<I", data, toc)
    # the last item's size is not stored: it ends with the section that holds the package
    sh_off, = struct.unpack_from("<I", data, 32)
    sh_size, sh_count = struct.unpack_from("<HH", data, 46)
    for i in range(sh_count):
        section = struct.unpack_from("<10I", data, sh_off + i * sh_size)
        if section[1] == 1 and section[4] <= start < section[4] + section[5]:
            end = section[4] + section[5] - toc
            break
    else:
        raise ValueError(f"{library}: no section holds the ICU data")
    items = []
    for i in range(count):
        name_at, item_at = struct.unpack_from("<II", data, toc + 4 + 8 * i)
        name = data[toc + name_at:data.index(b"\0", toc + name_at)]
        items.append((name, item_at))
    ends = [at for _, at in items[1:]] + [end]
    kept = [(name, data[toc + at:toc + stop]) for (name, at), stop in zip(items, ends)
            if not icu_unused(name.decode().split("/", 1)[1])]
    names, name_at = bytearray(), []
    for name, _ in kept:
        name_at.append(4 + 8 * len(kept) + len(names))
        names += name + b"\0"
    first = (4 + 8 * len(kept) + len(names) + 15) // 16 * 16
    body, item_at = bytearray(), []
    for _, item in kept:
        body += bytes(-len(body) % 16)
        item_at.append(first + len(body))
        body += item
    table = struct.pack("<I", len(kept)) + b"".join(struct.pack("<II", *p) for p in zip(name_at, item_at)) + names
    Path(output).write_bytes(data[start:toc] + table + bytes(first - len(table)) + body)
    return count, len(kept)


def main(args):
    if args[:1] == ["align"] and len(args) > 1:
        for name in args[1:]:
            print(f"slim: {name}: {align(Path(name))} entries aligned")
    elif args[:1] == ["store"] and len(args) > 1:
        for name in args[1:]:
            print(f"slim: {name}: {align(Path(name), DEX)} entries stored or aligned")
    elif args[:1] == ["gaps"] and len(args) > 2:
        print("slim: %d libraries without gaps, %d bytes less" % gaps(args[1], args[2:]))
    elif args[:1] == ["icu"] and len(args) == 3:
        print("slim: ICU data, %d items, %d kept" % icu(*args[1:]))
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main(sys.argv[1:])
