#!/usr/bin/env python3
"""needed.py DIR: print every DT_NEEDED library of an ELF file under DIR that no file under DIR provides (by file
name). Empty output = the tree is self-contained. Used by build.sh after the slim runtime is cut down."""
import os, struct, sys


def needed(path):
    with open(path, "rb") as f:
        b = f.read()
    if b[:4] != b"\x7fELF" or b[4] != 1:  # 32-bit ELF only (the runtime is armel)
        return []
    e = "<" if b[5] == 1 else ">"
    shoff, = struct.unpack_from(e + "I", b, 32)
    shentsize, shnum = struct.unpack_from(e + "HH", b, 46)
    secs = [struct.unpack_from(e + "IIIIIIIIII", b, shoff + i * shentsize) for i in range(shnum)]
    out = []
    for s in secs:
        if s[1] != 6:  # SHT_DYNAMIC
            continue
        strtab = secs[s[6]]  # sh_link -> .dynstr
        for off in range(s[4], s[4] + s[5], 8):
            tag, val = struct.unpack_from(e + "iI", b, off)
            if tag == 0:
                break
            if tag == 1:  # DT_NEEDED
                start = strtab[4] + val
                out.append(b[start:b.index(b"\0", start)].decode())
    return out


root = sys.argv[1]
have, want = set(), {}
for d, _, fs in os.walk(root):
    for n in fs:
        p = os.path.join(d, n)
        have.add(n)
        if os.path.islink(p) or not os.path.isfile(p):
            continue
        try:
            for lib in needed(p):
                want.setdefault(lib, p)
        except (OSError, struct.error, ValueError, IndexError):
            pass
for lib in sorted(set(want) - have):
    print(lib, "(needed by %s)" % os.path.relpath(want[lib], root))
