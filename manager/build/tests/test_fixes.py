"""USB storage, bundles, run records and settings: cases that went wrong before."""
import io
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
from unittest.mock import patch
import zipfile

sys.dont_write_bytecode = True
MANAGER = Path(__file__).resolve().parents[1] / "manager"
sys.path.insert(0, str(MANAGER))
import bundleapk
import nrmgr as m
import tv_lights
import wrapper_ipk


def archive(entries):
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w") as z:
        for name, data in entries.items():
            z.writestr(name, data)
    return out.getvalue()


def app(name, title="T"):
    d = Path(m.APPS) / (m.PREFIX + name)
    c = d / m.ART_CACHE
    c.mkdir(parents=True)
    (d / "app.apk").write_bytes(b"apk")
    (d / "appinfo.json").write_text(json.dumps({"title": title, "version": "1.0.1"}))
    (d / "apk.conf").write_text("PKG=a.b\n")
    (c / "x@app.apk@classes.vdex").write_bytes(b"v")
    shared = Path(m.RUN) / "shared.vdex"
    shared.write_bytes(b"shared")
    (c / "rt.vdex").symlink_to(shared)
    (d / "run" / "runs.log").write_text('{"ev": "end"}\n')
    return d


def usb_moves(root):
    usb = Path(m.USB_ROOT) / "sda" / "sda1"
    usb.mkdir(parents=True)
    assert m.claim_usb_drive(str(usb))[0]
    d = app("one")
    order = []
    real_sync, real_remove = os.sync, m.storage_files.remove_tree
    with patch.object(os, "sync", lambda: (order.append("sync"), real_sync())), \
            patch.object(m.storage_files, "remove_tree", lambda p: (order.append("rm"), real_remove(p))):
        ok, msg = m.move_app_to_usb(d.name)
    assert ok, msg
    assert order[0] == "sync", order  # on the stick before the originals go
    copy = Path(os.path.realpath(d / m.ART_CACHE)) / "rt.vdex"
    assert not copy.is_symlink() and copy.read_bytes() == b"shared"  # FAT has no links

    (Path(m.USB_ROOT) / "sdb").mkdir()  # plugged in again under another name
    os.rename(usb, Path(m.USB_ROOT) / "sdb" / "sdb1")
    os.rmdir(Path(m.USB_ROOT) / "sda")
    m.detect_usb_drives(fresh=True)
    on, ok, drive = m.app_usb_state(d.name)
    assert on and ok and drive.endswith("/sdb/sdb1"), (on, ok, drive)

    new = root / "new.apk"  # an update installed over the app on USB
    new.write_bytes(archive({"AndroidManifest.xml": b"x", "classes.dex": b"NEW"}))
    old_copy = Path(os.path.realpath(d / "app.apk")).parent

    def install(_uri, _payload, _done, timeout, poll):
        (d / "appinfo.json").write_text(json.dumps({"title": "T", "version": "1.0.5"}))
        (d / "app.apk").unlink()
        (d / "app.apk").write_bytes(b"part")
        assert not poll(), "reported finished before app.apk was complete"
        (d / "app.apk").write_bytes(new.read_bytes())
        assert poll()
        return '{"state": "installed"}'

    with patch.object(m, "runtime_available", lambda: True), patch.object(m, "room_for", lambda *a: None), \
            patch.object(m, "lunapub_until", install), patch.object(m, "prepare_app", lambda a: ""), \
            patch.object(m.apkinfo, "info", lambda p: {"package": "a.b", "icon_png": b"x"}), \
            patch.object(m, "app_id_for", lambda p: d.name), \
            patch.object(m, "build_ipk", lambda *a, **k: (open(a[6], "w").close(), "1.0.5")[1]):
        ok, msg = m.install_apk(str(new), "test")
    assert ok, msg
    assert not (d / m.ART_CACHE).is_symlink() and not old_copy.exists()

    (d / m.ART_CACHE).symlink_to(old_copy / "gone")  # a cache link left by an older manager
    assert m.move_app_to_internal(d.name)[0] and not (d / m.ART_CACHE).is_symlink()


def bundles(root):
    apk = {"AndroidManifest.xml": b"x", "classes.dex": b"d"}
    for extra, kind in (({}, "single"), ({"assets/a.apk": b"1", "assets/b.apk": b"2"}, "single"), ({"manifest.json": b"{}"}, "single"),
                        ({"base/x": b""}, "single")):
        f = root / "t.apk"
        f.write_bytes(archive({**apk, **extra}))
        assert bundleapk.detect_bundle(str(f)) == kind, extra
    f.write_bytes(archive({"toc.pb": b"", "universal.apk": archive(apk)}))
    assert bundleapk.select_splits(str(f))[0] == "universal.apk"


def running():
    d = app("two")
    log = d / "run" / "runs.log"
    with patch.object(m.report, "_uptime", lambda: 1000.0):
        now = int(time.time())
        for rec, want in (({"ev": "start", "t": now - 500, "up": 500}, True), ({"ev": "end", "t": now}, False),
                          ({"ev": "start", "t": now - 90000, "up": 500}, False)):  # before the TV was restarted
            log.write_text(json.dumps(rec) + "\n")
            assert m._app_running(d.name) == want, rec
    launcher = (MANAGER / "assets" / "launcher.sh").read_text()
    head = launcher[launcher.index("refuse()"):launcher.index("# settings: run/settings.conf")]
    assert "exit 1" not in head.split("\n", 1)[1], "a start refused without an end record"


def settings():
    d = app("three")
    real = m.read_settings

    def slow(a):
        st = real(a)
        time.sleep(.05)
        return st
    with patch.object(m, "read_settings", slow):
        ts = [threading.Thread(target=m.set_settings, args=(d.name,), kwargs=k) for k in ({"dpad": "mouse"}, {"hw": False}, {"startup": "speed"})]
        [t.start() for t in ts]
        [t.join() for t in ts]
    st = real(d.name)
    assert (st["DPAD"], st["HWDEC"], st["STARTUP"]) == ("mouse", "0", "speed"), st


def package(root):
    apk, ipk = root / "p.apk", root / "p.ipk"
    apk.write_bytes(archive({"AndroidManifest.xml": b"x"}))
    with patch.object(m, "jail_files", lambda: (False, "test")):
        m.build_ipk(m.PREFIX + "pack", "T", str(apk), b"PNG", "a.b", True, str(ipk))
    data = subprocess.run(["ar", "p", str(ipk), "data.tar.gz"], stdout=subprocess.PIPE, check=True).stdout
    seen = {"."}
    for ti in tarfile.open(fileobj=io.BytesIO(data)):  # webOS 3 leaves out what comes before its folder
        name = os.path.normpath(ti.name)
        assert (os.path.dirname(name) or ".") in seen, name
        if ti.isdir():
            seen.add(name)
    assert any(d.endswith("/bin") for d in seen)


def lights(root):
    log = root / "vdec.log"
    log.write_text("noise " * 50 + "\n" + "[1] atlvdec: OPEN codec=h264 1x1\nfirst frame presented\n" + "x\n" * 1000)
    t = tv_lights._log_text(str(log))
    assert len(t) < 100 and tv_lights._video_outcome(t)[0] == "ok"


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp).resolve()
    for name in ("APPS", "RUN", "WORK", "USB_ROOT"):
        setattr(m, name, str(root / name.lower()))
        os.makedirs(getattr(m, name))
    m.USB_CONF, m.STATUS, m.LOG = (str(root / "run" / n) for n in ("usb.conf", "status", "log"))
    m.cleanup_helper_sync = lambda: None
    m.jail_files = lambda: (True, "")
    usb_moves(root)
    bundles(root)
    running()
    settings()
    package(root)
    lights(root)
page = (MANAGER / "assets" / "manager.js").read_text()
assert "[s.apps,s.legacy]" in page and re.search(r"const q=esc\(\(a\.title\|\|''\)\.replace\(", page)
assert "ensure_ascii=False" in Path(wrapper_ipk.__file__).read_text()
print("manager fixes ok")
