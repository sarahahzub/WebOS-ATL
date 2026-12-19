"""The Screen on GPU light on TVs whose driver needs a window (Mali): the manager opens no test window of its own
and takes the result from the apps' own start checks. No TV needed."""
import os
import sys
import tempfile
from unittest.mock import patch
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'manager'))
import nrmgr as m

OK = ("AppRun: TV GL driver /usr/lib/libEGL.so.1: GPU through the Wayland window (Mali-G57, OpenGL ES 3.2 v1, "
      "platform display, wl_egl from /usr/lib/libwayland-egl.so.1) -> ATL_GL=lg GSK=ngl\n")
FAIL = ("AppRun: TV GL driver /usr/lib/libEGL.so.1: no-display in the check, Wayland window check: fail: "
        "GTK draws on the CPU -> ATL_GL=sw\n")
MALI = {"egl_load": "ok", "platform": "none", "result": "no-display", "rc": "1", "decision": "ATL_GL=sw"}
POWERVR = {"egl_load": "ok", "platform": "surfaceless", "result": "ok", "pixel": "ff0000ff", "gl_renderer": "PowerVR",
           "decision": "ATL_GL=lg GSK=ngl"}


def light(apps, probe, off=()):
    with tempfile.TemporaryDirectory() as td:
        m.APPS = td
        m._scan_cache.clear()
        for i, (name, log) in enumerate(apps):
            r = Path(td) / (m.PREFIX + name) / "run"
            r.mkdir(parents=True)
            (r.parent / "appinfo.json").write_text('{"title": "%s"}' % name)
            (r / "app.log").write_text(log)
            (r / "nr.log").write_text("start\n")
            os.utime(r / "app.log", (1000 + i, 1000 + i))
            os.utime(r / "nr.log", (1000 + i, 1000 + i))
            if name in off:
                (r / "gpu-off").touch()
        m.gpu_check = lambda fresh=False: probe
        lights, line = m.tv_status()
        return lights[0], line


# Verify what the manager actually passes to AppRun, even if a parent
# process exported settings that would normally request a window.
with patch.dict(os.environ, ATL_GL_PROBE_WINDOW="1", WAYLAND_DISPLAY="wayland-0"), \
        patch.object(m.subprocess, "run") as run, patch.object(m, "log"):
    run.return_value.stdout = b"result=no-display\n"
    assert m.gpu_check()["result"] == "no-display"
    env = run.call_args.kwargs["env"]
    assert env["ATL_GL_PROBE_WINDOW"] == "0" and env["ATL_GL_PROBE_ONLY"] == "1"
    assert "WAYLAND_DISPLAY" not in env

g, line = light([], MALI)
assert g[0] == "none", g
g, line = light([("video", OK)], MALI)
assert g[0] == "ok" and "video drew on the GPU" in g[2], g
assert "Mali-G57" in line, line
g, _ = light([("old", OK), ("new", FAIL)], MALI)          # the newest start decides
assert g[0] == "bad", g
g, _ = light([("files", "AppRun: GPU off for this app\n"), ("video", OK)], MALI, off=("files",))
assert g[0] == "warn" and "files" in g[2], g
# Mali-G510 (webOS 11.2): the default display draws the test pixel, but AppRun still goes by the window check
MALI_DEFAULT = {"egl_load": "ok", "platform": "default", "result": "ok", "pixel": "ff0000ff", "rc": "0",
                "gl_renderer": "Mali-G510", "decision": "ATL_GL=sw"}
g, _ = light([], MALI_DEFAULT)
assert g[0] == "none", g
g, _ = light([("video", OK)], MALI_DEFAULT)
assert g[0] == "ok" and "video drew on the GPU" in g[2], g
g, _ = light([("video", FAIL)], MALI_DEFAULT)
assert g[0] == "bad" and "window check failed" in g[2], g
g, _ = light([("video", OK)], POWERVR)                     # a driver that checks without a window: unchanged
assert g[0] == "ok" and "read back" in g[2], g
print('GPU light checks passed')
