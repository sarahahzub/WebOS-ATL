"""DRM plugin discovery: parallel probe deadline, ordering, malformed manifests."""
import json
import os
from pathlib import Path
import shlex
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "manager"))
import drm_plugins


def make_plugin(root, name, priority=0, script="exit 0", manifest=None):
    d = root / "drm" / name
    d.mkdir(parents=True)
    if manifest is None:
        manifest = {"name": name, "arch": "arm", "abi": 1, "entry": name + ".so",
                    "probe": name + "-probe", "priority": priority}
    (d / "manifest.json").write_text(json.dumps(manifest), encoding="utf-8")
    (d / (name + ".so")).write_bytes(b"provider")
    probe = d / (name + "-probe")
    probe.write_text("#!/bin/sh\n" + script + "\n", encoding="utf-8")
    probe.chmod(0o755)
    return d


with tempfile.TemporaryDirectory() as td:
    base = Path(td)
    manager, run = base / "manager", base / "run"
    marker = base / "probed"
    for i in range(3):
        make_plugin(run, "hang%d" % i, priority=5,
                    script="echo hang%d >> %s\nsleep 30" % (i, shlex.quote(str(marker))))
    good_low = make_plugin(run, "good-low", priority=2)
    good_hi = make_plugin(run, "good-hi", priority=9)
    # malformed manifests must be isolated and skipped
    bad = run / "drm" / "bad-object"
    bad.mkdir(parents=True)
    (bad / "manifest.json").write_text("[]", encoding="utf-8")
    bad2 = run / "drm" / "bad-json"
    bad2.mkdir(parents=True)
    (bad2 / "manifest.json").write_text("{", encoding="utf-8")

    t0 = time.monotonic()
    names = drm_plugins.refresh(manager, run, probe_timeout=0.3)
    elapsed = time.monotonic() - t0
    assert elapsed < 1.5, elapsed
    assert names == ["good-hi", "good-low"], names
    assert sorted(marker.read_text().splitlines()) == ["hang0", "hang1", "hang2"]
    conf = (run / "drm" / "active.conf").read_text(encoding="utf-8")
    assert "ENV_ATL_DRM_PROVIDER=%s:%s\n" % (good_hi / "good-hi.so", good_low / "good-low.so") in conf, conf
    assert "bad-" not in conf and "hang" not in conf

# ABI must be a JSON integer, not a boolean or float that compares equal in Python.
with tempfile.TemporaryDirectory() as td:
    base = Path(td)
    manager, run = base / "manager", base / "run"
    valid = {"name": "good", "arch": "arm", "abi": 1, "entry": "good.so",
             "probe": "good-probe", "priority": 1}
    make_plugin(run, "good", manifest=valid)
    for name, abi in (("bool", True), ("float", 1.0), ("string", "1"), ("other", 2)):
        m = dict(valid, name=name, entry=name + ".so", probe=name + "-probe", abi=abi)
        make_plugin(run, name, manifest=m)
    names = drm_plugins.refresh(manager, run, probe_timeout=1)
    assert names == ["good"], names

print("DRM plugin parallel-probe tests passed")
