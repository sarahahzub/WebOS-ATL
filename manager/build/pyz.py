#!/usr/bin/env python3
# pyz.py: compile the bundled python3.13 stdlib into a .pyc zip. Run it in the atl32-build container
# after mkpy3.sh and before py3.tgz is made, with the container's /usr/bin/python3.13 (the one
# mkpy3.sh packages), so the bytecode magic matches.
#   /tmp/py3/lib/python3.13/*.py  ->  /tmp/py3/lib/python313.zip (<path>.pyc)
# lib-dynload/, cacert.pem and other non-.py files are left as they are.
import os, shutil, sys, zipfile, py_compile, importlib.util

L = "/tmp/py3/lib/python3.13"
OUT = "/tmp/py3/lib/python313.zip"

def in_dynload(path):
    return "lib-dynload" in path.split(os.sep)

z = zipfile.ZipFile(OUT, "w", zipfile.ZIP_DEFLATED, compresslevel=9)
n = 0
failed = []
for r, ds, fs in os.walk(L):
    if in_dynload(r):
        ds[:] = []
        continue
    ds[:] = [d for d in ds if d != "__pycache__"]
    for f in fs:
        if not f.endswith(".py"):
            continue
        src = os.path.join(r, f)
        rel = os.path.relpath(src, L)
        c = importlib.util.cache_from_source(src)
        try:
            py_compile.compile(src, cfile=c, doraise=True, optimize=-1,
                               invalidation_mode=py_compile.PycInvalidationMode.UNCHECKED_HASH)
        except Exception as e:
            failed.append((rel, str(e)))
            continue
        z.write(c, rel[:-3] + ".pyc")
        n += 1
z.close()
print("pyz: zipped %d modules, zip %d kB" % (n, os.path.getsize(OUT) // 1024))
if failed:
    print("pyz: %d compile failures:" % len(failed))
    for rel, e in failed:
        print("  %s: %s" % (rel, e))
    sys.exit(1)
# remove the .py sources and __pycache__ dirs (keep lib-dynload, non-.py data)
for r, _ds, fs in os.walk(L, topdown=False):
    if in_dynload(r):
        continue
    for f in fs:
        if f.endswith(".py"):
            os.unlink(os.path.join(r, f))
    if os.path.basename(r) == "__pycache__":
        shutil.rmtree(r, ignore_errors=True)
print("pyz: .py sources removed")
