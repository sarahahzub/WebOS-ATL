"""DRM plugin upload/install: archive safety, manifest validation, probe check, replace/rollback."""
import io
import json
import os
from pathlib import Path
import sys
import tarfile
import tempfile
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "manager"))
import drm_plugins


def files(name="demo", manifest=None, entry=b"provider-v1", probe="#!/bin/sh\nexit 0\n"):
    if manifest is None:
        manifest = {"name": name, "arch": "arm", "abi": 1, "entry": name + ".so",
                    "probe": name + "-probe", "priority": 1}
    return {
        name + "/manifest.json": json.dumps(manifest).encode(),
        name + "/" + name + ".so": entry,
        name + "/" + name + "-probe": probe.encode(),
    }


def make_tar(entries):
    data = io.BytesIO()
    with tarfile.open(fileobj=data, mode="w:gz") as t:
        for name, content in entries.items():
            info = tarfile.TarInfo(name)
            info.size = len(content)
            info.mode = 0o644
            t.addfile(info, io.BytesIO(content))
    return data.getvalue()


def make_zip(entries):
    data = io.BytesIO()
    with zipfile.ZipFile(data, "w", zipfile.ZIP_DEFLATED) as z:
        for name, content in entries.items():
            z.writestr(name, content)
    return data.getvalue()


with tempfile.TemporaryDirectory() as td:
    base = Path(td)
    manager, run = base / "manager", base / "run"
    bundles = base / "bundles"
    bundles.mkdir()

    # tar.gz from the release layout, with one top-level folder
    good = bundles / "demo.tar.gz"
    good.write_bytes(make_tar(files()))
    ok, msg = drm_plugins.install_plugin(str(good), str(manager), str(run), "demo.tar.gz")
    assert ok, msg
    target = run / "drm" / "demo"
    assert (target / "demo.so").read_bytes() == b"provider-v1"
    assert os.access(target / "demo-probe", os.X_OK)
    conf = (run / "drm" / "active.conf").read_text()
    assert str(target / "demo.so") in conf
    listed = drm_plugins.installed_plugins(str(manager), str(run))
    assert len(listed) == 1 and listed[0]["name"] == "demo" and listed[0]["active"], listed

    # zip at archive root, replacing the existing plugin
    new = bundles / "demo2.zip"
    new.write_bytes(make_zip({k.replace("demo/", ""): v for k, v in
                              files(entry=b"provider-v2", manifest={
                                  "name": "demo", "arch": "arm", "abi": 1, "entry": "demo.so",
                                  "probe": "demo-probe", "priority": 2}).items()}))
    ok, msg = drm_plugins.install_plugin(str(new), str(manager), str(run), "demo2.zip")
    assert ok, msg
    assert (target / "demo.so").read_bytes() == b"provider-v2"
    assert [p.name for p in (run / "drm").iterdir() if p.name.startswith(".old-")] == []

    # a failing probe leaves the installed plugin untouched
    badprobe = bundles / "bad-probe.zip"
    badprobe.write_bytes(make_zip({k.replace("demo/", ""): v for k, v in
                                   files(entry=b"broken", probe="#!/bin/sh\nexit 1\n").items()}))
    ok, msg = drm_plugins.install_plugin(str(badprobe), str(manager), str(run), "bad-probe.zip")
    assert not ok and "probe" in msg.lower(), msg
    assert (target / "demo.so").read_bytes() == b"provider-v2"

    # traversal, links and bad manifests are rejected without touching the outside file
    evil = base / "evil.txt"
    evil.write_text("keep")
    traversal = bundles / "traversal.zip"
    traversal.write_bytes(make_zip({"../evil.txt": b"bad"}))
    ok, msg = drm_plugins.install_plugin(str(traversal), str(manager), str(run), "t.zip")
    assert not ok and evil.read_text() == "keep" and "unsafe path" in msg, msg

    link = bundles / "link.tar.gz"
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode="w:gz") as t:
        info = tarfile.TarInfo("demo/link")
        info.type = tarfile.SYMTYPE
        info.linkname = "/etc/passwd"
        t.addfile(info)
    link.write_bytes(raw.getvalue())
    ok, msg = drm_plugins.install_plugin(str(link), str(manager), str(run), "link.tar.gz")
    assert not ok and "link" in msg.lower(), msg
    bad_path = bundles / "tar-path.tar.gz"
    bad_path.write_bytes(make_tar({"demo/../../evil.txt": b"bad"}))
    ok, msg = drm_plugins.install_plugin(str(bad_path), str(manager), str(run), "tar-path.tar.gz")
    assert not ok and "unsafe path" in msg, msg

    for label, manifest in (
        ("wrong-arch", {"name": "x", "arch": "x86", "abi": 1, "entry": "x.so", "probe": "x-probe"}),
        ("bool-abi", {"name": "x", "arch": "arm", "abi": True, "entry": "x.so", "probe": "x-probe"}),
        ("float-abi", {"name": "x", "arch": "arm", "abi": 1.0, "entry": "x.so", "probe": "x-probe"}),
        ("bad-name", {"name": "../x", "arch": "arm", "abi": 1, "entry": "x.so", "probe": "x-probe"}),
        ("missing-probe", {"name": "x", "arch": "arm", "abi": 1, "entry": "x.so", "probe": "nope"}),
    ):
        b = bundles / (label + ".zip")
        b.write_bytes(make_zip(files(name="x", manifest=manifest)))
        ok, msg = drm_plugins.install_plugin(str(b), str(manager), str(run), label)
        assert not ok, (label, msg)

    # remove refreshes active.conf and keeps the page listing accurate
    ok, msg = drm_plugins.remove_plugin(str(manager), str(run), "demo")
    assert ok, msg
    assert not target.exists()
    assert "demo.so" not in (run / "drm" / "active.conf").read_text()
    assert drm_plugins.installed_plugins(str(manager), str(run)) == []

assets = Path(__file__).resolve().parents[1] / "manager" / "assets"
assert "probe passed" in (assets / "manager.js").read_text(encoding="utf-8")
assert "falls back to ClearKey/L3 stub" in (assets / "index.html").read_text(encoding="utf-8")
print("DRM plugin install/remove tests passed")
