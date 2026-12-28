"""Exercise real wrapper construction, with storage and installer calls kept local."""
import io
import json
import os
from pathlib import Path
import struct
import sys
import tarfile
import tempfile
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "manager"))
import nrmgr as m
import bundleapk as bundle


def archive(entries):
    data = io.BytesIO()
    with zipfile.ZipFile(data, "w", zipfile.ZIP_DEFLATED) as z:
        for filename, content in entries.items():
            z.writestr(filename, content)
    return data.getvalue()


def check_splits(root):
    master = {"AndroidManifest.xml": b"manifest", "classes.dex": b"app"}
    outer = {"toc.pb": b"", "splits/base-master.apk": archive(master)}
    upload = root / "test.apks"
    merged = root / "app.apk"
    upload.write_bytes(archive(outer))
    bundle.merge_to_apk(upload, merged)
    with zipfile.ZipFile(merged) as z:
        assert set(z.namelist()) == set(master)
    so = "lib/armeabi-v7a/libdemo.so"
    outer["splits/base-armeabi_v7a.apk"] = archive({so: b"arm" * 200000})
    outer["splits/base-arm64_v8a.apk"] = archive({"lib/arm64-v8a/libdemo.so": b"other"})
    upload.write_bytes(archive(outer))
    bundle.merge_to_apk(upload, merged)
    with zipfile.ZipFile(merged) as z:
        assert set(z.namelist()) == set(master) | {so}
        assert z.read(so) == b"arm" * 200000
        info = z.getinfo(so)
        assert info.compress_type == zipfile.ZIP_STORED
        assert (info.header_offset + 30 + len(so) + len(info.extra)) % 4096 == 0
    del outer["splits/base-armeabi_v7a.apk"]
    upload.write_bytes(archive(outer))
    try:
        bundle.select_splits(upload)
    except bundle.BundleError:
        pass
    else:
        raise AssertionError("64-bit only bundle was accepted")
    return merged


def places(path):
    """name -> (where its data starts, compressed or not)"""
    raw = path.read_bytes()
    with zipfile.ZipFile(path) as z:
        return {i.filename: (i.header_offset + 30 + sum(struct.unpack_from("<HH", raw, i.header_offset + 26)), i.compress_type)
                for i in z.infolist()}


def check_compact(root):
    """an app's code is on the TV once: dex uncompressed in the APK, no libraries of other processors"""
    code, arm = b"dex\n035\0" * 5000 + b"odd", b"\x7fELF" * 3000
    content = {"AndroidManifest.xml": b"manifest" * 9, "classes.dex": code, "classes2.dex": code[::-1],
               "lib/armeabi-v7a/libdemo.so": arm, "lib/arm64-v8a/libdemo.so": arm, "lib/x86/libdemo.so": arm,
               "assets/classes.dex": code, "assets/caf\u00e9.txt": b"name" * 50, "META-INF/CERT.RSA": b"certificate"}
    apk = root / "upload.apk"
    data = bytearray(archive(content))
    # names as Android's tools write them: UTF-8 without the flag for it
    for sig, at in ((b"PK\3\4", 6), (b"PK\1\2", 8)):
        pos = data.find(sig)
        while pos >= 0:
            data[pos + at + 1] &= ~8
            pos = data.find(sig, pos + 4)
    # a signature block in front of the directory
    end = data.rindex(b"PK\5\6")
    directory, = struct.unpack_from("<I", data, end + 16)
    body = b"pairs" * 40
    size = struct.pack("<Q", len(body) + 24)
    block = size + body + size + b"APK Sig Block 42"
    struct.pack_into("<I", data, end + 16, directory + len(block))
    data[directory:directory] = block
    apk.write_bytes(data)

    before = m._apk_parts(apk)
    assert before[2] == 2 * len(code) and bundle.stored_dex(apk) == 0
    asked = []
    assert not bundle.compact_apk(apk, lambda *a: asked.append(a)) and apk.read_bytes() == data
    assert not bundle.is_compact(apk)
    held = open(apk, "rb")
    assert bundle.compact_apk(apk, lambda size, dex: True)
    assert os.fstat(held.fileno()).st_size == 0
    held.close()
    assert bundle.is_compact(apk) and asked[0][1] == 2 * len(code) and abs(apk.stat().st_size - asked[0][0]) < 9000
    after = places(apk)
    raw = apk.read_bytes()
    with zipfile.ZipFile(apk) as z:
        assert z.testzip() is None
        assert {i.filename: z.read(i) for i in z.infolist()} == \
            {n: c for n, c in content.items() if not n.startswith(("lib/arm64", "lib/x86"))}
        directory = z.start_dir
    for name in ("classes.dex", "classes2.dex"):
        assert after[name][0] % 4 == 0 and after[name][1] == zipfile.ZIP_STORED
    assert after["assets/classes.dex"][1] == zipfile.ZIP_DEFLATED
    assert raw[directory - len(block):directory] == block
    libs, nlib, code_size = m._apk_parts(apk)
    assert (libs, nlib) == before[:2] and code_size == 2 * len(code) // 20
    assert not bundle.compact_apk(apk) and apk.read_bytes() == raw and not list(root.glob("*.compact"))

    # Only libraries for other processors: they are all there is, so they stay.
    other = root / "other.apk"
    other.write_bytes(archive({"AndroidManifest.xml": b"m", "lib/x86/libdemo.so": arm}))
    assert not bundle.compact_apk(other)

    # Nothing of a damaged APK is replaced.
    broken = bytearray(archive({"AndroidManifest.xml": b"m", "classes.dex": code}))
    broken[broken.index(b"classes.dex") + 20] ^= 255
    other.write_bytes(broken)
    with patch.object(m, "APPS", str(root)), patch.object(m, "free_mb", return_value=500), \
            patch.object(m, "COMPANION", str(root / "no drive")), patch.object(m, "status"), patch.object(m, "log"):
        m._compact(str(other), "test")
        assert other.read_bytes() == broken and not list(root.glob("*.compact"))
        # The USB helper checks signatures: with it, or with its drive, an APK stays as it came.
        for there in (root / "no drive", root / m.COMPANION_ID):
            apk.write_bytes(data)
            there.mkdir()
            m._compact(str(apk), "test")
            assert apk.read_bytes() == data
            there.rmdir()
        # It must never need more room than the APK as it came: with too little, or only just enough for that, it stays.
        need = m._need_mb(len(data), 0, before[1], before[2], 0)
        for free in (0, 20, need - 1):
            with patch.object(m, "free_mb", return_value=free):
                m._compact(str(apk), "test")
                assert apk.read_bytes() == data
        with patch.object(m, "_need_mb", return_value=501):
            m._compact(str(apk), "test")
            assert apk.read_bytes() == data
        m._compact(str(apk), "test")
        assert apk.read_bytes() == raw
    # Only an upload or a download is rewritten, not the installed APK a rebuild starts from.
    calls = []
    with patch.object(m, "install_apk", lambda *a, **k: calls.append(k) or (True, "")), patch.object(m, "APPS", str(root)), \
            patch.object(m, "installed_density_split", return_value=None), patch.object(m, "WORK", str(root)):
        m._install_file(str(apk), "upload")
        app = root / (m.PREFIX + "demo")
        app.mkdir()
        (app / "app.apk").write_bytes(data)
        m.rebuild_app(app.name)
    assert calls == [{"compact": True}, {}]


def check_wrapper(root, apk):
    pkg = "org.demo.a_b"
    name = m.app_id_for(pkg)
    folder = root / name
    folder.mkdir()
    (folder / "apk.conf").write_text("PKG=org.demo.ab\n")
    alternate = m.app_id_for(pkg)
    assert alternate != name and len(alternate) <= len(m.PREFIX) + 40
    (root / alternate).mkdir()
    (root / alternate / "apk.conf").write_text("PKG=" + pkg + "\n")
    folder.rename(root / "old")
    assert m.app_id_for(pkg) == alternate
    (root / alternate / "appinfo.json").write_text('{"version":"1.0.77"}')

    def installer(method, args, fin, timeout, poll):
        assert not poll() and args["id"] == alternate
        data = Path(args["ipkUrl"]).read_bytes()
        start = data.index(b"data.tar.gz")
        size = int(data[start + 48:start + 58])
        assert len(data) == start + 60 + size + size % 2
        with tarfile.open(fileobj=io.BytesIO(data[start+60:start+60+size]), mode="r:gz") as tar:
            base = "./usr/palm/applications/" + alternate
            assert tar.extractfile(base + "/app.apk").read() == apk.read_bytes()
            meta = json.load(tar.extractfile(base + "/appinfo.json"))
            assert meta["version"] != "1.0.77"
            # An explicit installer failure wins even if metadata already changed.
            (root / alternate / "appinfo.json").write_text(json.dumps(meta))
        return '{"state":"failed","errorText":"fixture failure"}'

    with patch.object(m, "runtime_available", return_value=True), \
            patch.object(m.apkinfo, "info", return_value={"package": pkg, "icon_png": b"icon"}), \
            patch.object(m, "room_for", return_value=None), \
            patch.object(m, "lunapub_until", installer), patch.object(m.time, "time", return_value=60077):
        # run/ stays when an app is installed over itself: the GPU gets another try
        (root / alternate / "run").mkdir()
        (root / alternate / "run/gpu-off").touch()
        (root / alternate / "run/gpu-failed").touch()
        ok, result = m.install_apk(str(apk), "test")
        assert not ok and "fixture failure" in result
        assert not (root / alternate / "run/gpu-off").exists() and not (root / alternate / "run/gpu-failed").exists()


def check_left_folder(root):
    """webOS 3 keeps the folder of a removed app, with the run/ of an app that was opened"""
    pkg = "org.demo.left"
    name = m.app_id_for(pkg)
    folder = root / name

    def remover(method, args, fin, timeout, poll):
        assert method.endswith("/dev/remove") and not poll()
        for f in ("appinfo.json", "apk.conf", "app.apk"):
            (folder / f).unlink()
        assert poll()
        return '{"id":"%s","statusValue":31,"details":{"state":"removed"}}' % name

    def put():
        (folder / "run").mkdir(parents=True, exist_ok=True)
        (folder / "apk.conf").write_text("PKG=%s\n" % pkg)
        (folder / "appinfo.json").write_text('{"title":"Demo","version":"1.0.1"}')
        (folder / "app.apk").write_bytes(b"x")
        (folder / "run/private").mkdir(exist_ok=True)
        (folder / "run/private/f").write_text("old")

    rmtree = m.shutil.rmtree
    with patch.object(m, "lunapub", return_value=""), patch.object(m, "lunapub_until", remover), \
            patch.object(m, "detect_usb_drives", return_value=[]), patch.object(m, "cleanup_helper_sync"), \
            patch.object(m.time, "sleep", side_effect=AssertionError("must not wait")):
        put()
        assert m.remove_app(name) == (True, "removed") and not folder.exists()  # the manager may delete the rest
        put()
        assert name in [a["id"] for a in m.installed()]
        with patch.object(m.shutil, "rmtree", lambda p, **k: None):  # it may not
            assert m.remove_app(name) == (True, "removed")
    assert (folder / "run/private/f").exists() and not m.app_there(name)
    assert name not in [a["id"] for a in m.installed()]
    assert m.app_id_for(pkg) == name  # free again, also the third time
    (folder / "apk.conf").write_text("PKG=org.other\n")
    assert m.app_id_for(pkg) != name
    (folder / "apk.conf").unlink()
    if os.getuid():
        folder.chmod(0)
        assert m.app_there(name)  # cannot be read: not taken for empty
        folder.chmod(0o755)
    with patch.object(m.shutil, "rmtree", lambda p, **k: None):
        m._run_afresh(name)
    assert not list((folder / "run").iterdir()) and (folder / "run").stat().st_mode & 0o777 == 0o777
    assert len(list(folder.glob("run.old-*/private/f"))) == 1
    m._run_afresh(name)
    rmtree(folder)


def check_transfers():
    class Broken(io.BytesIO):
        def read(self, n):
            if self.tell():
                raise TimeoutError("interrupted")
            return super().read(n)

    class Request:
        headers = {"Content-Length": "16"}
        path = "/api/upload?name=sample.apk"

        def authed(self):
            return True

        def send(self, code, body, *args):
            assert not json.loads(body)["ok"]

    class Busy(io.BytesIO):
        def read(self, n):
            assert m.lock.acquire(False)
            return super().read(n)

    with patch.object(m, "_install_file") as install:
        with patch.object(m.urllib.request, "urlopen", return_value=Broken(b"x" * 65536)):
            assert not m.work(m.from_url, "https://example.invalid/test.apk")[0]
        for source in (io.BytesIO(b"abc"), Broken(b"abc"), Busy(b"x" * 16)):
            req = Request()
            req.rfile = source
            try:
                m.H.do_POST(req)
            finally:
                if m.lock.locked():
                    m.lock.release()
        with patch.object(m, "MAX_APK", 8), \
                patch.object(m.urllib.request, "urlopen", return_value=io.BytesIO(b"x" * 9)):
            assert not m.work(m.from_url, "https://example.invalid/large.apk")[0]
        req = Request()
        req.rfile = io.BytesIO(b"x" * 16)
        def disk_full(source, dest, size):
            dest.write(source.read(2))
            raise OSError(28, "No space left on device")
        with patch.object(m, "_receive", disk_full):
            m.H.do_POST(req)
        install.assert_not_called()
    assert not list(Path(m.WORK).iterdir())


def check_move(root):
    name = m.PREFIX + "move"
    folder = root / name
    cache = folder / m.ART_CACHE
    cache.mkdir(parents=True)
    file = cache / "classes.vdex"
    file.write_bytes(b"cache")
    apk = folder / "app.apk"
    apk.write_bytes(b"test")
    m.USB_ROOT = str(root / "usb")
    drive = root / "usb/dev/part"
    drive.mkdir(parents=True)
    m.atl_usb_drive = lambda **kw: {"mount": str(drive)}
    m.storage_files.art_cache_complete = lambda d: True
    m.cleanup_helper_sync = lambda: None
    original = m.os.symlink

    def fail_second(dst, src):
        if src == str(cache):
            raise OSError("interrupted")
        original(dst, src)

    copy = m.storage_files._copy_to_usb
    def fail_copy(src, dst):
        if src == str(cache):
            Path(dst).mkdir()
            raise OSError("USB full")
        return copy(src, dst)

    with patch.object(m.storage_files, "_copy_to_usb", fail_copy):
        assert not m.move_app_to_usb(name)[0]
    assert not apk.is_symlink() and not cache.is_symlink()
    assert not list(drive.rglob("app.apk")) and not list(drive.rglob("art-arm"))
    with patch.object(m.os, "symlink", fail_second):
        assert not m.move_app_to_usb(name)[0]
    assert not apk.is_symlink() and not cache.is_symlink()
    assert apk.read_bytes() == b"test" and file.read_bytes() == b"cache"
    assert not list(drive.rglob("app.apk"))
    assert m.move_app_to_usb(name)[0]
    assert apk.is_symlink() and cache.is_symlink()
    assert m.move_app_to_internal(name)[0] and apk.read_bytes() == b"test"


with tempfile.TemporaryDirectory() as td:
    root = Path(td)
    m.APPS, m.WORK = td, str(root / "work")
    Path(m.WORK).mkdir()
    m.jail_files = lambda: (None, "unavailable")
    m.log = m.status = lambda *args: None
    check_wrapper(root, check_splits(root))
    check_left_folder(root)
    (root / "compact").mkdir()
    check_compact(root / "compact")
    check_transfers()
    m.jail_files = lambda: (True, "")
    check_move(root)
    print("PASS: split selection, code stored once, streaming IPK, install state, IDs, removed apps, interrupted transfers and USB rollback")
