"""Stream a webOS application wrapper, including the APK, into an IPK archive."""
import io
import json
import os
import tarfile
import time

import apkinfo


def _ti(name, mode, size=0, kind=tarfile.REGTYPE, uid=0, gid=0):
    ti = tarfile.TarInfo(name)
    ti.type, ti.mode, ti.size = kind, mode, size
    ti.uid, ti.gid = uid, gid
    # no name exists for an app uid (app users are not in /etc/passwd): an empty name makes a name-based
    # extractor fall back to the numeric uid instead of resolving "root" to 0
    ti.uname = ti.gname = "" if uid else "root"
    ti.mtime = int(time.time())
    return ti


def write_ipk(appid, title, apk_path, icon_png, pkg, leanback, out_path, splash_png, gl, resources,
              *, manager, launcher, previous_version, jail):
    base = "./usr/palm/applications/" + appid
    version = int(time.time()) % 60000
    if previous_version == "1.0.%d" % version:
        version = (version + 1) % 60000
    appinfo = {"id": appid, "version": "1.0.%d" % version, "vendor": "ATL WebOS (no root)",
               "type": "native", "main": "bin/run", "title": title, "icon": "icon.png", "largeIcon": "icon.png",
               "iconColor": "#1b1d22", "noSplashOnLaunch": True, "disableBackHistoryAPI": True, "useAllMouseButtons": True}
    if splash_png:
        appinfo["noSplashOnLaunch"] = False
        appinfo["splashBackground"] = "splash.png"
    conf = "PKG=%s\nAPK=app.apk\n%s" % (pkg, "LEANBACK=1\nDPAD=keys\n" if leanback else "DPAD=keys\n")
    if resources:
        conf += "DENSITY_SPLIT=1\n"
    if gl:  # draws only with OpenGL (Flutter, Unity ...): LG's GPU driver (the runtime has no software GL)
        conf += "ENV_ATL_GL=lg\n"
    # extractNativeLibs="false": Android names the libraries "<apk>!/lib/<abi>/<name>" (run.sh, bionic's dladdr)
    libs_in_apk = apkinfo.native_libs_in_apk(apk_path)
    if libs_in_apk:
        conf += "LIBS_IN_APK=%s\n" % libs_in_apk
    files = [("appinfo.json", json.dumps(appinfo, indent=1, ensure_ascii=False).encode(), 0o644),
             ("apk.conf", conf.encode(), 0o644),
             ("icon.png", icon_png, 0o644),
             ("bin/run.sh", launcher, 0o755)]
    if resources:
        files.append(("density.apk", resources, 0o644))
    # rule 5: every app gets LG's signed jail files (next to appinfo.json, mode 0644), whether or not
    # it is on USB now, so a later move needs no reinstall. Without a verified pair the app is still
    # built — it just cannot use USB storage until the files are available.
    if jail[0]:
        files.append(("jail_app.conf", open(jail[0], "rb").read(), 0o644))
        files.append(("jail_app.conf.sig", open(jail[1], "rb").read(), 0o644))
    vdec = os.path.join(manager, "bin", "atlvdec")
    if os.path.isfile(vdec):  # bin/run = the hardware video helper (a copy: the luna role names the real exe)
        files.append(("bin/run", open(vdec, "rb").read(), 0o755))
        cbe = os.path.join(manager, "bin", "libatlcbe.so")
        if os.path.isfile(cbe):  # the web engine helper bin/run loads for --atlcbe (WebViews on the TV's engine)
            files.append(("bin/libatlcbe.so", open(cbe, "rb").read(), 0o644))
    else:  # an older manager without atlvdec: the script is bin/run, software video
        files.append(("bin/run", launcher, 0o755))
    if splash_png:
        files.append(("splash.png", splash_png, 0o644))
    apk_size = os.path.getsize(apk_path)
    size = sum(len(b) for _, b, _ in files) + apk_size
    # the app folder is 0777 and owned by the manager's uid, so the manager can rename app.apk in it
    # later whatever ownership the installer applies (some create it root-owned 0755)
    mgr_uid, mgr_gid = os.getuid(), os.getgid()
    # plain USTAR, no PAX headers: webOS 3's installer drops the files of paths over 100 characters that PAX
    # names (issue 19: the bin/py3 modules); USTAR stores them as prefix + name, up to 255
    control = ("Package: %s\nVersion: %s\nSection: misc\nPriority: optional\nArchitecture: arm\nInstalled-Size: %d\n"
               "Maintainer: ATL WebOS\nDescription: %s (ATL WebOS, no root)\nwebOS-Package-Format-Version: 2\n"
               "webOS-Packager-Version: x.y.x\n" % (appid, appinfo["version"], size // 1024, title)).encode()
    ctl = io.BytesIO()
    with tarfile.open(fileobj=ctl, mode="w:gz", format=tarfile.USTAR_FORMAT) as tf:
        tf.addfile(_ti("./control", 0o644, len(control)), io.BytesIO(control))

    def header(name, length):
        return ("%-16s%-12d%-6d%-6d%-8s%-10d`\n" %
                (name, int(time.time()), 0, 0, "100644", length)).encode()

    # Write data.tar.gz once. Seek back to the ar size field after gzip closes.
    # Using an unnamed descriptor keeps the temporary filename out of gzip.
    with os.fdopen(os.open(out_path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o644), "wb") as f:
        f.write(b"!<arch>\n")
        for name, content in (("debian-binary", b"2.0\n"), ("control.tar.gz", ctl.getvalue())):
            f.write(header(name, len(content)))
            f.write(content)
            if len(content) % 2:
                f.write(b"\n")
        pos = f.tell()
        f.write(header("data.tar.gz", 0))
        with tarfile.open(fileobj=f, mode="w:gz", format=tarfile.USTAR_FORMAT, compresslevel=1) as tf:
            for dname in ("./usr", "./usr/palm", "./usr/palm/applications"):
                tf.addfile(_ti(dname, 0o755, kind=tarfile.DIRTYPE))
            # a folder comes before what is in it: webOS 3's installer leaves out bin/ if it comes before the app's folder
            tf.addfile(_ti(base, 0o777, kind=tarfile.DIRTYPE, uid=mgr_uid, gid=mgr_gid))
            # bin/ 0777 as run/: the installer makes the app's files root's, and the manager replaces bin/run (the video
            # helper) there when it updates (upgrade_app_helpers); with 0755 apps it installed never got a new helper
            tf.addfile(_ti(base + "/bin", 0o777, kind=tarfile.DIRTYPE))
            tf.addfile(_ti(base + "/run", 0o777, kind=tarfile.DIRTYPE))
            for name, b, mode in files:
                tf.addfile(_ti(base + "/" + name, mode, len(b)), io.BytesIO(b))
            with open(apk_path, "rb") as apk:
                tf.addfile(_ti(base + "/app.apk", 0o644, apk_size), apk)
        length = f.tell() - pos - 60
        if length % 2:
            f.write(b"\n")
        f.seek(pos + 48)
        f.write(("%-10d" % length).encode())
    return appinfo["version"]
