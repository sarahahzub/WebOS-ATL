#!/usr/bin/env python3
"""fromreport.py LAYOUT_FILE VERSIONS_DIR VERSION: a TV's web engine layout from a problem report
(webview-engine-layout.txt, made on the TV by the manager's engdump.py) into the vtdump files genlayouts.py reads:
VERSIONS_DIR/round2/vtdump/VERSION/vtdump-<lib>-<class>.txt, names demangled. Then
  python3 genlayouts.py VERSIONS_DIR > layouts.inc
adds that webOS version's layout (with the dumps of the versions already there). Needs c++filt
(arm-linux-gnueabi-c++filt or the host's: the Itanium C++ names are the same)."""
import os
import re
import shutil
import subprocess
import sys

src, root, ver = sys.argv[1:4]
filt = shutil.which("arm-linux-gnueabi-c++filt") or shutil.which("c++filt")
if not filt:
    sys.exit("fromreport.py: needs c++filt")


def demangle(names):
    if not names:
        return []
    out = subprocess.run([filt], input="\n".join(names), capture_output=True, text=True, check=True).stdout
    return out.splitlines()


files, cur = {}, None
for line in open(src, encoding="utf-8", errors="replace"):
    line = line.rstrip("\n")
    if line.startswith("### "):
        name = line[4:].strip()
        k = 2
        while name in files:  # two classes with the same short name: keep both
            name = re.sub(r"(-\d+)?\.txt$", "-%d.txt" % k, name)
            k += 1
        cur = files.setdefault(name, [])
    elif line.startswith("#"):
        print(line)
    elif cur is not None and line:
        cur.append(line)

out = os.path.join(root, "round2", "vtdump", ver)
os.makedirs(out, exist_ok=True)
for name, lines in sorted(files.items()):
    heads = [re.match(r"== (\S+)  \((\d+) slots\)", l) for l in lines]
    slots = [re.match(r"(\s*\[\s*-?\d+\]\s+\S+\s+)(.*)", l) for l in lines]
    names = [h.group(1) if h else (s.group(2) if s else "") for h, s in zip(heads, slots)]
    dm = demangle(names)
    with open(os.path.join(out, name), "w") as f:
        for l, h, s, d in zip(lines, heads, slots, dm):
            if h:
                f.write("== %s  (%s slots)\n" % (d, h.group(2)))
            elif s:
                f.write("%s%s\n" % (s.group(1), d))
            else:
                f.write(l + "\n")
print("%d vtdump files in %s" % (len(files), out))
