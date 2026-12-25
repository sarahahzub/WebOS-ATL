#!/usr/bin/env python3
# pyz.py SCRIPTS: compile the bundled python3.13 stdlib into a .pyc zip. Run it in the atl32-build container
# after mkpy3.sh and before py3.tgz is made, with the container's /usr/bin/python3.13 (the one
# mkpy3.sh packages), so the bytecode magic matches.
#   /tmp/py3/lib/python3.13/*.py  ->  /tmp/py3/lib/python313.zip (<path>.pyc)
# Only modules that the .py files under SCRIPTS can reach go in, through any import statement, also one inside a
# function. The same sources give the same zip.
# lib-dynload/ keeps the binary modules those reach. cacert.pem and other non-.py files are left as they are.
import ast, modulefinder, os, shutil, sys, zipfile, py_compile, importlib.util
from pathlib import Path

L = "/tmp/py3/lib/python3.13"
OUT = "/tmp/py3/lib/python313.zip"
# what the interpreter and the codecs load by name
BY_NAME = ["site", "sitecustomize", "runpy", "codecs", "stringprep", "_strptime", "encodings.aliases",
           "encodings.ascii", "encodings.cp437", "encodings.idna", "encodings.latin_1", "encodings.punycode",
           "encodings.unicode_escape", "encodings.utf_8", "encodings.utf_8_sig",
           "encodings.utf_16", "encodings.utf_16_be", "encodings.utf_16_le"]
# what the companion for USB drives on rooted TVs, a separate program, imports when it runs on this python
COMPANION = ["ctypes", "fcntl", "hashlib", "hmac", "json", "pathlib", "re", "runpy", "secrets", "shutil", "socket",
              "stat", "struct", "subprocess", "tempfile", "time", "zipfile"]
# help, debuggers and tests: only their own command lines and interactive use lead there
TOOLS = ["_pyrepl", "bdb", "code", "curses", "doctest", "pdb", "pydoc", "readline", "rlcompleter", "unittest"]


def in_dynload(path):
    return "lib-dynload" in path.split(os.sep)


def imports(folder):
    names, own = set(), set()
    for path in Path(folder).rglob("*.py"):
        own.add(path.stem)
        for node in ast.walk(ast.parse(path.read_text(encoding="utf-8"))):
            if isinstance(node, ast.Import):
                names |= {a.name for a in node.names}
            elif isinstance(node, ast.ImportFrom) and node.module and not node.level:
                names |= {node.module} | {node.module + "." + a.name for a in node.names}
    return {n for n in names if n.partition(".")[0] not in own}


def reachable(folder):
    finder = modulefinder.ModuleFinder(path=[L, L + "/lib-dynload"], excludes=TOOLS)
    wanted = imports(folder) | set(COMPANION)
    for name in sorted(wanted | set(BY_NAME)):
        try:
            finder.import_hook(name)
        except ImportError:
            # an attribute of a module, or a module this python does not have (Windows, optional)
            if name in BY_NAME:
                raise
    top = {n.partition(".")[0] for n in wanted}
    missing = sorted(n for n in top if n not in finder.modules and n not in sys.builtin_module_names)
    if missing:
        sys.exit("pyz: imported but not in the standard library: " + " ".join(missing))
    return {os.path.relpath(m.__file__, L) for m in finder.modules.values() if m.__file__}


if len(sys.argv) != 2:
    sys.exit("usage: pyz.py SCRIPTS")
keep = reachable(sys.argv[1])
z = zipfile.ZipFile(OUT, "w", zipfile.ZIP_DEFLATED, compresslevel=9)
n = left = 0
failed = []
for r, ds, fs in os.walk(L):
    if in_dynload(r):
        ds[:] = []
        continue
    ds[:] = sorted(d for d in ds if d != "__pycache__")
    for f in sorted(fs):
        if not f.endswith(".py"):
            continue
        src = os.path.join(r, f)
        rel = os.path.relpath(src, L)
        if rel not in keep:
            left += 1
            continue
        c = importlib.util.cache_from_source(src)
        try:
            py_compile.compile(src, cfile=c, doraise=True, optimize=-1,
                               invalidation_mode=py_compile.PycInvalidationMode.UNCHECKED_HASH)
        except Exception as e:
            failed.append((rel, str(e)))
            continue
        entry = zipfile.ZipInfo(rel[:-3] + ".pyc", (1980, 1, 1, 0, 0, 0))
        entry.compress_type = zipfile.ZIP_DEFLATED
        entry.external_attr = 0o644 << 16
        with open(c, "rb") as code:
            z.writestr(entry, code.read())
        n += 1
z.close()
binary = os.path.join(L, "lib-dynload")
for f in sorted(os.listdir(binary)):
    if f.endswith(".so") and os.path.join("lib-dynload", f) not in keep:
        os.unlink(os.path.join(binary, f))
        left += 1
print("pyz: zipped %d modules, left out %d, zip %d kB" % (n, left, os.path.getsize(OUT) // 1024))
if failed:
    print("pyz: %d compile failures:" % len(failed))
    for rel, e in failed:
        print("  %s: %s" % (rel, e))
    sys.exit(1)
# remove the .py sources and __pycache__ dirs (keep lib-dynload and non-.py data)
for r, _ds, fs in os.walk(L, topdown=False):
    if in_dynload(r):
        continue
    for f in fs:
        if f.endswith(".py"):
            os.unlink(os.path.join(r, f))
    if os.path.basename(r) == "__pycache__":
        shutil.rmtree(r, ignore_errors=True)
print("pyz: .py sources removed")
