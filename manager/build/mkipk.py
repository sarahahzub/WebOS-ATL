"""Build io.github.sarahahzub.webosatl_<ver>_arm.ipk: the no-root ATL test app (runtime unpacked in the app folder)."""
import gzip, io, json, os, shutil, subprocess, sys, tarfile, tempfile, time

VER = sys.argv[1] if len(sys.argv) > 1 else "0.0.1"
PACKAGER_VERSION = "1.0.0"  # version of this packager (mkipk.py); the control field must name a real version
ID = "io.github.sarahahzub.webosatl"
SRC = os.path.expanduser("~/nr")
STAGE = os.environ.get("NR_STAGE", f"{SRC}/stage/{ID}")
OUT = os.path.join(os.environ.get("NR_OUT", SRC), f"{ID}_{VER}_arm.ipk")
BASE = f"usr/palm/applications/{ID}"

appinfo = {"id": ID, "version": VER, "vendor": "ATL WebOS", "type": "native", "main": "bin/run",
           "title": "ATL WebOS", "icon": "icon.png", "largeIcon": "icon.png", "iconColor": "#1b1d22",
           "noSplashOnLaunch": False, "splashBackground": "splash.png", "disableBackHistoryAPI": True}


def norm(ti):
    ti.uid = ti.gid = 0
    ti.uname = ti.gname = "root"
    ti.mtime = int(time.time())
    # The manager runs jailed as another uid, so everything must be world-readable:
    # files 0644 or 0755, dirs 0755, run/ 0777 (logs and PIN go there).
    if ti.isdir():
        ti.mode = 0o777 if ti.name.endswith("/run") else 0o755
    elif ti.isreg():
        ti.mode = 0o755 if ti.mode & 0o111 else 0o644
    return ti


def add_bytes(tf, name, data, mode=0o644):
    ti = tarfile.TarInfo(name)
    ti.size = len(data)
    ti.mode = mode
    norm(ti)
    tf.addfile(ti, io.BytesIO(data))


data = tempfile.TemporaryFile()
size = 0
# plain USTAR, no PAX headers: webOS 3's installer drops the files of paths over 100 characters that PAX
# names (issue 19: the bin/py3 modules); USTAR stores them as prefix + name, up to 255
with tarfile.open(fileobj=data, mode="w", format=tarfile.USTAR_FORMAT) as tf:
    for d in ("usr", "usr/palm", "usr/palm/applications", BASE):
        ti = tarfile.TarInfo(d); ti.type = tarfile.DIRTYPE; ti.mode = 0o755; norm(ti); tf.addfile(ti)
    add_bytes(tf, f"{BASE}/appinfo.json", json.dumps(appinfo, indent=1).encode())
    # the apps repo checker can't open an IPK without usr/palm/packages/<id>/packageinfo.json
    pkg = {"app": ID, "id": ID, "loc_name": appinfo["title"], "package_format_version": 2,
           "vendor": appinfo["vendor"], "version": VER}
    # NR_SERVICES=<dir>: JS services of the package, one folder per service id (usr/palm/services/<id>/)
    svc_root = os.environ.get("NR_SERVICES")
    if svc_root:
        svcs = sorted(n for n in os.listdir(svc_root) if os.path.isdir(os.path.join(svc_root, n)))
        pkg["services"] = svcs
        for d in ("usr/palm/services",):
            ti = tarfile.TarInfo(d); ti.type = tarfile.DIRTYPE; ti.mode = 0o755; norm(ti); tf.addfile(ti)
        for svc in svcs:
            ti = tarfile.TarInfo(f"usr/palm/services/{svc}"); ti.type = tarfile.DIRTYPE; ti.mode = 0o755; norm(ti); tf.addfile(ti)
            for n in sorted(os.listdir(os.path.join(svc_root, svc))):
                b = open(os.path.join(svc_root, svc, n), "rb").read()
                add_bytes(tf, f"usr/palm/services/{svc}/{n}", b)
                size += len(b)
    pkginfo = json.dumps(pkg, indent=1).encode()
    for d in ("usr/palm/packages", f"usr/palm/packages/{ID}"):
        ti = tarfile.TarInfo(d); ti.type = tarfile.DIRTYPE; ti.mode = 0o755; norm(ti); tf.addfile(ti)
    add_bytes(tf, f"usr/palm/packages/{ID}/packageinfo.json", pkginfo)
    size += len(pkginfo)
    for root, dirs, files in os.walk(STAGE):
        dirs.sort()
        rel = os.path.relpath(root, STAGE)
        for n in sorted(dirs) + sorted(files):
            p = os.path.join(root, n)
            arc = f"{BASE}/{n}" if rel == "." else f"{BASE}/{rel}/{n}"
            if n == "appinfo.json" and rel == ".":
                continue
            ti = tf.gettarinfo(p, arc)
            norm(ti)
            if ti.isreg():
                size += ti.size
                with open(p, "rb") as f:
                    tf.addfile(ti, f)
            else:
                tf.addfile(ti)
control = (f"Package: {ID}\nVersion: {VER}\nSection: misc\nPriority: optional\nArchitecture: arm\n"
           f"Installed-Size: {size // 1024}\nMaintainer: ATL WebOS <https://github.com/sarahahzub/WebOS-ATL>\nDescription: ATL WebOS without root: Android apps on the TV\n"
           f"webOS-Package-Format-Version: 2\nwebOS-Packager-Version: {PACKAGER_VERSION}\n").encode()
ctl = io.BytesIO()
with tarfile.open(fileobj=ctl, mode="w:gz", format=tarfile.USTAR_FORMAT) as tf:
    add_bytes(tf, "control", control)


def compress(tar):
    """gzip, with libdeflate where it is installed: about 3% smaller than zlib's level 9, read by the same installers"""
    tool = shutil.which("libdeflate-gzip")
    tar.seek(0)
    if not tool:
        print("mkipk: no libdeflate-gzip (libdeflate-tools), a larger package", file=sys.stderr)
        return gzip.compress(tar.read(), 9)
    return subprocess.run([tool, "-12", "-c"], stdin=tar, stdout=subprocess.PIPE, check=True).stdout


def ar_member(name, b):
    h = f"{name:<16}{int(time.time()):<12}{0:<6}{0:<6}{'100644':<8}{len(b):<10}`\n".encode()
    return h + b + (b"\n" if len(b) % 2 else b"")


with open(OUT, "wb") as f:
    f.write(b"!<arch>\n")
    f.write(ar_member("debian-binary", b"2.0\n"))
    f.write(ar_member("control.tar.gz", ctl.getvalue()))
    f.write(ar_member("data.tar.gz", compress(data)))
print(OUT, os.path.getsize(OUT), "installed", size)
