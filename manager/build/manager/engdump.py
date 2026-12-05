"""engdump: the TV web engine's class layouts, for problem reports (stdlib only, Python 3.7+).

ATL's WebViews run on the TV's own web engine (LG's libcbe.so) through the atlcbe helper (native/atlcbe). The helper
fills in LG's C++ classes by their vtable slots, and the slot order changes between webOS versions. A TV with a
webOS version we have no layout for may crash the helper (webOS 11.2: "helper exited with 139"). This module reads
the vtables straight from the TV's libraries, the way native/atlcbe/vtdump.py does on a firmware copy, so one
report from such a TV gives what genlayouts.py needs for a new layout:

  libcbe.so:        every vtable of namespace webos (WebViewBase, WebAppWindowBase, WebOSMainDelegate ...)
  libWebAppMgr*.so: WebAppMgr's subclasses (BlinkWebView, WebAppWaylandWindow ...): they name the slots
  WebAppMgr:        its WebOSMainDelegate subclass

Output: one text file, a "### vtdump-<lib>-<class>.txt" header per vtable and vtdump.py's lines under it, with
mangled names (the TV has no c++filt; native/atlcbe/fromreport.py demangles and splits it). The names are the
libraries' own symbols, nothing about the user: the report does not redact this file. Cached in the manager's run
folder per library size and time, so it is read once per firmware (a few seconds for the 120 MB libcbe.so).
"""
import glob
import mmap
import os
import re
import struct

ENGINE = "/usr/lib/libcbe.so"
WAM_LIBS = "/usr/lib/libWebAppMgr*.so*"
WAM_EXE = "/usr/bin/WebAppMgr"
CACHE = "engine-layout.txt"
# vtables to dump: (library kind, mangled-name test)
_WANT = {
    "cbe": lambda n: n.startswith("_ZTVN5webos") or "WebOSMainDelegate" in n,
    "wam": lambda n: any(k in n for k in ("BlinkWebView", "WebAppWaylandWindow", "WebOSMain", "Delegate")),
}
SHT_SYMTAB, SHT_RELA, SHT_NOBITS, SHT_NOTE, SHT_REL, SHT_DYNSYM = 2, 4, 8, 7, 9, 11


class Elf:
    """a little-endian ELF32 file (ARM), mapped read-only"""

    def __init__(self, path):
        self.path = path
        self.f = open(path, "rb")
        self.m = mmap.mmap(self.f.fileno(), 0, access=mmap.ACCESS_READ)
        if self.m[:4] != b"\x7fELF" or self.m[4] != 1 or self.m[5] != 1:
            raise ValueError("not a 32-bit little-endian ELF file")
        h = struct.unpack_from("<16sHHIIIIIHHHHHH", self.m, 0)
        shoff, shentsize, shnum, shstrndx = h[6], h[11], h[12], h[13]
        self.secs = [struct.unpack_from("<10I", self.m, shoff + i * shentsize) for i in range(shnum)]
        so = self.secs[shstrndx][4] if shstrndx < shnum else 0
        self.names = [self._str(so, s[0]) for s in self.secs]

    def close(self):
        self.m.close()
        self.f.close()

    def _str(self, off, i):
        e = self.m.find(b"\0", off + i)
        return self.m[off + i:e].decode("ascii", "replace")

    def section(self, name):
        for n, s in zip(self.names, self.secs):
            if n == name:
                return s
        return None

    def symbols(self, sec):
        """[(name, value, size, shndx)] of a symbol table section"""
        st = self.secs[sec[6]][4]
        out = []
        for name, value, size, info, other, shndx in struct.iter_unpack("<IIIBBH", self.m[sec[4]:sec[4] + sec[5]]):
            out.append((self._str(st, name) if name else "", value, size, shndx))
        return out

    def word(self, va):
        for n, s in zip(self.names, self.secs):
            if s[3] and s[3] <= va < s[3] + s[5] and s[1] != SHT_NOBITS:
                return struct.unpack_from("<I", self.m, s[4] + va - s[3])[0]
        return None

    def build_id(self):
        for s in self.secs:
            if s[1] == SHT_NOTE:
                o = s[4]
                while o + 12 <= s[4] + s[5]:
                    nsz, dsz, typ = struct.unpack_from("<III", self.m, o)
                    name = self.m[o + 12:o + 12 + nsz]
                    d = o + 12 + ((nsz + 3) & ~3)
                    if typ == 3 and name.startswith(b"GNU"):
                        return self.m[d:d + dsz].hex()
                    o = d + ((dsz + 3) & ~3)
        return None


def vtables(elf, want):
    """vtdump.py's output for the vtables whose mangled name passes want: [(mangled name, [lines])]"""
    syms, vts = {}, []
    for kind in (SHT_DYNSYM, SHT_SYMTAB):  # readelf -s order: .dynsym first, then .symtab
        for sec in [s for s in elf.secs if s[1] == kind]:
            for name, value, size, shndx in elf.symbols(sec):
                if shndx == 0 or not name:
                    continue
                syms.setdefault(value & ~1, name)
                if name.startswith("_ZTV") and size and want(name):
                    vts.append((value, size, name))
    vts = sorted(set(vts), key=lambda v: v[2])
    if not vts:
        return []
    # dynamic relocations with a symbol, inside the vtables: slot address -> imported symbol
    lo, hi = min(v for v, _, _ in vts), max(v + s for v, s, _ in vts)
    rel = {}
    for sec in elf.secs:
        if sec[1] not in (SHT_REL, SHT_RELA) or sec[6] >= len(elf.secs):
            continue
        symtab = elf.secs[sec[6]]
        if symtab[1] not in (SHT_DYNSYM, SHT_SYMTAB):
            continue
        fmt = "<II" if sec[1] == SHT_REL else "<IIi"
        hits = []
        for e in struct.iter_unpack(fmt, elf.m[sec[4]:sec[4] + sec[5]]):
            if lo <= e[0] < hi and e[1] >> 8:
                hits.append((e[0], e[1] >> 8))
        if hits:
            st = elf.secs[symtab[6]][4]
            for off, si in hits:
                name_off = struct.unpack_from("<I", elf.m, symtab[4] + si * 16)[0]
                rel[off] = elf._str(st, name_off)
    out = []
    for v, size, name in vts:
        lines = ["== %s  (%d slots)" % (name, size // 4)]
        for i in range(size // 4):
            a = v + 4 * i
            if a in rel:
                lines.append("  [%2d] %-6s %s" % (i - 2, "import", rel[a]))
            else:
                w = elf.word(a) or 0
                lines.append("  [%2d] %-6s %s" % (i - 2, "local", syms.get(w & ~1, "0x%x" % w)))
        out.append((name, lines))
    return out


def _short(path):
    b = os.path.basename(path)
    return re.sub(r"\.so(\.[0-9.]*)?$", "", b)


def _class(mangled):
    """a short class name for the file header: _ZTVN5webos11WebViewBaseE -> WebViewBase, _ZTV12BlinkWebView -> ..."""
    parts, s = [], mangled[4:]
    if s.startswith("N"):
        s = s[1:]
    while s and s[0].isdigit():
        n = int(re.match(r"\d+", s).group(0))
        s = s[len(str(n)):]
        parts.append(s[:n])
        s = s[n:]
    return parts[-1] if parts else mangled


def libraries():
    """[(kind, path)] of the engine's libraries on this TV"""
    out = []
    if os.path.isfile(ENGINE):
        out.append(("cbe", ENGINE))
    seen = set()
    for p in sorted(glob.glob(WAM_LIBS)):
        r = os.path.realpath(p)
        if r not in seen and os.path.isfile(r):
            seen.add(r)
            out.append(("wam", r))
    if os.path.isfile(WAM_EXE):
        out.append(("wam", WAM_EXE))
    return out


def identity(libs):
    parts = []
    for _, p in libs:
        try:
            st = os.stat(p)
            parts.append("%s %d %d" % (p, st.st_size, int(st.st_mtime)))
        except OSError:
            pass
    return "; ".join(parts)


def _versions(elf):
    """Chromium version strings in the engine's read-only data (e.g. Chrome/120.0.6099.270)"""
    s = elf.section(".rodata")
    if not s:
        return []
    found = []
    for m in re.finditer(rb"(?:Chrome|Chromium)/\d{2,3}\.\d+\.\d+\.\d+|\b\d{2,3}\.0\.\d{4}\.\d{1,3}\b",
                         elf.m[s[4]:s[4] + s[5]]):
        t = m.group(0).decode()
        if t not in found:
            found.append(t)
        if len(found) >= 6:
            break
    return found


def dump(libs=None):
    """the layout text (str) for the libraries on this TV"""
    libs = libraries() if libs is None else libs
    out = ["# ATL WebOS: the TV web engine's vtables (engdump.py; native/atlcbe/fromreport.py turns this into",
           "# vtdump files for genlayouts.py). Libraries: %s" % (identity(libs) or "none found")]
    for kind, path in libs:
        try:
            elf = Elf(path)
        except (OSError, ValueError, struct.error) as e:
            out.append("# %s: cannot read (%s)" % (path, e))
            continue
        try:
            info = "# %s: build-id %s" % (path, elf.build_id() or "?")
            if kind == "cbe":
                info += ", versions %s" % (", ".join(_versions(elf)) or "?")
            out.append(info)
            for name, lines in vtables(elf, _WANT[kind]):
                out.append("### vtdump-%s-%s.txt" % (_short(path), _class(name)))
                out += lines
        except (struct.error, IndexError, ValueError) as e:
            out.append("# %s: cannot parse (%s)" % (path, e))
        finally:
            elf.close()
    return "\n".join(out) + "\n"


def cached(rundir):
    """the layout text as bytes, from <rundir>/engine-layout.txt when it is for these libraries; None without
    libcbe.so (no TV engine) or when it cannot be made"""
    libs = libraries()
    if not libs or libs[0][0] != "cbe":
        return None
    ident = identity(libs)
    p = os.path.join(rundir, CACHE)
    try:
        with open(p, "rb") as f:
            data = f.read()
        if data.split(b"\n", 2)[1].endswith(ident.encode()):
            return data
    except (OSError, IndexError):
        pass
    try:
        data = dump(libs).encode()
    except Exception as e:  # a report must never fail because of this
        return ("# engdump failed: %r\n" % e).encode()
    try:
        with open(p + ".tmp", "wb") as f:
            f.write(data)
        os.replace(p + ".tmp", p)
    except OSError:
        pass
    return data


if __name__ == "__main__":
    import sys
    if len(sys.argv) > 1:  # engdump.py cbe=LIB wam=LIB ...: a firmware copy
        print(dump([tuple(a.split("=", 1)) for a in sys.argv[1:]]), end="")
    else:
        print(dump(), end="")
