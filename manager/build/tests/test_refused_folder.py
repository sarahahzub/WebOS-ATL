#!/usr/bin/env python3
"""Some TVs do not let the manager write into an app's folder. What the page sets then waits in the manager's own folder and
the real launcher takes it over; where the folder can be written to, nothing waits and nothing changes. Run as root, the
manager and the app are two users, as on a TV; otherwise the folder is locked while the manager writes."""
import os, subprocess, sys, tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "manager"))
import nrmgr as m

SH = os.environ.get("TEST_SH", "sh").split()
ROOT = os.getuid() == 0
MANAGER, APP = 6107, 6108
APPRUN = '#!/bin/sh\n[ -f "$T/crash" ] && exit 1\nenv > "$T/env"\n: > "$T/ended"\nexit 0\n'
SHIM = """#!/usr/bin/env python3
import os, socket, sys, time
s = socket.socket(socket.AF_UNIX)
s.bind(sys.argv[-1])
s.listen(8)
end = time.time() + 10
while time.time() < end and not os.path.exists(os.environ["T"] + "/ended"): time.sleep(.05)
"""


def as_user(uid, fn):
    """fn() as this user; its result"""
    if not ROOT:
        return fn()
    os.seteuid(uid)
    try:
        return fn()
    finally:
        os.seteuid(0)


with tempfile.TemporaryDirectory(prefix="rf") as td:
    td = Path(td)
    td.chmod(0o755)
    appid = m.PREFIX + "test"
    app, manager = td / appid, td / "io.test"
    m.APPS, m.D, m.RUN, m.WORK = str(td), str(manager), str(manager / "run"), str(manager / "run/work")
    m.LOG, m.STATUS = str(manager / "run/nrmgr.log"), str(manager / "run/status.txt")
    run, wait = app / "run", manager / "run/apps" / appid
    for d in (app / "bin", run, manager / "bin", manager / "rt", manager / "run/work", td / "x", td / "t"):
        d.mkdir(parents=True)
    script = m.RUN_SH.replace("@MANAGER@", "io.test")
    for old, new in (("/tmp/xdg", str(td / "x")), ("/tmp/atlnr", str(td / "nr"))):
        assert old in script, old
        script = script.replace(old, new)
    launcher = app / "bin/run.sh"
    for path, text in ((launcher, script), (manager / "rt/AppRun", APPRUN), (manager / "bin/xdgshim", SHIM)):
        path.write_text(text)
        path.chmod(0o755)
    (app / "apk.conf").write_text("PKG=org.demo\n")
    (app / "appinfo.json").write_text('{"title": "Demo"}')
    (app / "app.apk").write_text("")
    if ROOT:
        for d, uid in ((manager, MANAGER), (app, APP), (td / "x", APP), (td / "t", APP)):
            for p in [d, *d.rglob("*")]:
                os.chown(p, uid, uid)

    def lock(on):
        if ROOT:
            run.chmod(0o755 if on else 0o777)
            (app / "bin").chmod(0o755 if on else 0o777)
        else:
            run.chmod(0o555 if on else 0o777)
            (app / "bin").chmod(0o555 if on else 0o777)

    def page(fn, *a, **kw):
        return as_user(MANAGER, lambda: fn(appid, *a, **kw))

    def start():
        """one start of the app: its environment"""
        if not ROOT and run.stat().st_mode & 0o777 == 0o555:
            run.chmod(0o755)  # the app's own folder, which the manager found locked
        for name in ("ended", "env"):
            (td / "t" / name).unlink(missing_ok=True)
        (td / "x" / ("wayland-" + appid.replace(".", "-"))).unlink(missing_ok=True)
        kw = dict(user=APP, group=APP, extra_groups=[]) if ROOT else {}
        r = subprocess.run([*SH, str(launcher)], env=dict(PATH=os.environ["PATH"], T=str(td / "t")), cwd="/", timeout=40,
                           stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, **kw)
        assert "ermission denied" not in r.stderr and "cannot create" not in r.stderr, r.stderr
        return dict(l.split("=", 1) for l in (td / "t/env").read_text().splitlines() if "=" in l)

    # a normal TV: written into the app's folder, nothing waits
    lock(False)
    ok, msg = page(m.set_settings, av="old")
    assert ok and msg.startswith("saved: applies") and (run / "settings.conf").read_text() == "ENV_ATL_AV_MODE=A\n"
    assert page(m.extra_logging, True)[0] and (run / "extra-logging-on").exists() and page(m.extra_requested)
    assert page(m.extra_logging, False)[0] and not (run / "extra-logging-on").exists() and not page(m.extra_requested)
    assert not wait.parent.exists() and not Path(m.LOG).exists()
    assert start()["ATL_AV_MODE"] == "A" and (run.stat().st_mode & 0o777) == 0o777

    # locked: what is set waits, the page shows it, the log says why
    lock(True)
    ok, msg = page(m.set_settings, av="new", hw=False)
    assert ok and msg.startswith("saved: applies"), msg
    assert (run / "settings.conf").read_text() == "ENV_ATL_AV_MODE=A\n"
    assert page(m.read_settings) == {"ENV_ATL_AV_MODE": "B", "HWDEC": "0"}
    ok, msg = page(m.extra_logging, True)
    assert ok and "every start" in msg and page(m.extra_requested) and not (run / "extra-logging-on").exists()
    log = Path(m.LOG).read_text()
    assert "Permission denied" in log and "run %s uid" % ("755" if ROOT else "555") in log and "manager uid" in log
    lock(False)
    (run / "gpu-off").write_text("x")
    if ROOT:
        os.chown(run / "gpu-off", APP, APP)
    lock(True)
    ok, msg = page(m.set_settings, skia="gpu")
    assert ok and "GPU drawing will retry" in msg and (run / "gpu-off").exists() and (wait / "gpu-again").exists()

    # the next start takes it over, and opens the folder
    env = start()
    assert env["ATL_AV_MODE"] == "B" and "ATL_HWDEC" not in env and "XDGSHIM_DEBUG" in env
    assert (run / "extra-logging-on").exists() and not (run / "gpu-off").exists() and not (wait / "gpu-again").exists()
    assert (run.stat().st_mode & 0o777) == 0o777
    # so the next change goes there again and wins
    ok, msg = page(m.set_settings, av="old")
    assert ok and not (wait / "settings.conf").exists() and "ENV_ATL_AV_MODE=A" in (run / "settings.conf").read_text()
    assert start()["ATL_AV_MODE"] == "A"

    # locked again: extra logging off waits too
    lock(True)
    assert page(m.extra_logging, False)[0] and not page(m.extra_requested) and (run / "extra-logging-on").exists()
    assert "XDGSHIM_DEBUG" not in start() and not (run / "extra-logging-on").exists()

    # an older launcher the manager cannot change: the page asks for a Reinstall
    lock(False)
    launcher.write_bytes(launcher.read_bytes().replace(m.WAIT_RUN, b""))
    lock(True)
    ok, msg = page(m.set_settings, av="new")
    assert ok and "Reinstall" in msg, msg
    ok, msg = page(m.extra_logging, True)
    assert ok and "Reinstall" in msg, msg
    # and gets the lines at the manager's start where it can
    lock(False)
    assert page(m.upgrade_launcher_stamp) and page(m.launcher_takes_over) and launcher.read_text() == script

    # the report names the folder's owner and mode
    m.gpu_fields = lambda: []
    z, summary, _name = page(m.problem_report)
    assert "App folder" in summary and "run 777 uid" in summary, summary
    # nothing is left of a removed app
    page(m._waited)
    assert not wait.exists()
    # other errors are still errors
    def full(*a):
        raise OSError(28, "No space left on device")
    publish, m._publish = m._publish, full
    assert page(m.set_settings, av="old") == (False, "cannot save ([Errno 28] No space left on device)")
    m._publish = publish
print("Refused folder checks passed" + (" (two users)" if ROOT else ""))
