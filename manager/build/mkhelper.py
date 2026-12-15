"""mkhelper.py OUT_DIR: the manager's uninstall-cleanup helper, io.github.sarahahzub.webosatl.clean_<ver>_all.ipk,
as OUT_DIR/clean.ipk plus OUT_DIR/clean.version (the manager installs it when missing or older). A hidden web app
(nothing to open) and its JS service manager/clean/service.js; see nrmgr.py "uninstall cleanup"."""
import io, json, os, sys, tarfile, time

VER = "1.1.1"
ID = "io.github.sarahahzub.webosatl.clean"
SVC = ID + ".service"
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = sys.argv[1]
ICON = os.path.join(HERE, "manager", "art", "icon.png")


def add(tf, name, data=None, mode=0o644):
    ti = tarfile.TarInfo(name)
    ti.uid = ti.gid = 0
    ti.uname = ti.gname = "root"
    ti.mtime = int(time.time())
    if data is None:
        ti.type = tarfile.DIRTYPE
        ti.mode = 0o755
        tf.addfile(ti)
        return
    ti.mode = mode
    ti.size = len(data)
    tf.addfile(ti, io.BytesIO(data))


a = "usr/palm/applications/" + ID
s = "usr/palm/services/" + SVC
files = {
    a + "/appinfo.json": json.dumps({"id": ID, "version": VER, "vendor": "ATL WebOS", "type": "web", "main": "index.html",
                                     "title": "ATL WebOS cleanup", "icon": "icon.png", "visible": False}, indent=1).encode(),
    a + "/index.html": b"<!doctype html><title>ATL WebOS cleanup</title><p>Removes the Android apps of ATL WebOS when the ATL WebOS manager is uninstalled.",
    a + "/icon.png": open(ICON, "rb").read(),
    s + "/service.js": open(os.path.join(HERE, "manager", "clean", "service.js"), "rb").read(),
    s + "/package.json": json.dumps({"name": SVC, "main": "service.js"}).encode(),
    s + "/services.json": json.dumps({"id": SVC, "description": "ATL WebOS uninstall cleanup",
                                      "services": [{"name": SVC, "description": "ATL WebOS uninstall cleanup"}]}).encode(),
    "usr/palm/packages/%s/packageinfo.json" % ID: json.dumps({"app": ID, "id": ID, "loc_name": "ATL WebOS cleanup",
                                                                 "package_format_version": 2, "vendor": "ATL WebOS",
                                                                 "version": VER, "services": [SVC]}).encode(),
}
dirs = set()
for n in files:
    p = os.path.dirname(n)
    while p not in (".", ""):
        dirs.add(p)
        p = os.path.dirname(p)
data = io.BytesIO()
with tarfile.open(fileobj=data, mode="w:gz", format=tarfile.USTAR_FORMAT) as tf:
    for d in sorted(dirs):
        add(tf, d)
    for n in sorted(files):
        add(tf, n, files[n])
size = sum(len(v) for v in files.values())
control = ("Package: %s\nVersion: %s\nSection: misc\nPriority: optional\nArchitecture: all\nInstalled-Size: %d\n"
           "Maintainer: ATL WebOS\nDescription: ATL WebOS uninstall cleanup\nwebOS-Package-Format-Version: 2\n"
           "webOS-Packager-Version: 1.0.0\n" % (ID, VER, max(1, size // 1024))).encode()
ctl = io.BytesIO()
with tarfile.open(fileobj=ctl, mode="w:gz", format=tarfile.USTAR_FORMAT) as tf:
    add(tf, "control", control)


def member(name, b):
    h = ("%-16s%-12d%-6d%-6d%-8s%-10d`\n" % (name, int(time.time()), 0, 0, "100644", len(b))).encode()
    return h + b + (b"\n" if len(b) % 2 else b"")


os.makedirs(OUT, exist_ok=True)
with open(os.path.join(OUT, "clean.ipk"), "wb") as f:
    f.write(b"!<arch>\n" + member("debian-binary", b"2.0\n") + member("control.tar.gz", ctl.getvalue()) +
            member("data.tar.gz", data.getvalue()))
open(os.path.join(OUT, "clean.version"), "w").write(VER + "\n")
print(os.path.join(OUT, "clean.ipk"), os.path.getsize(os.path.join(OUT, "clean.ipk")))
