#!/usr/bin/env python3
"""The manager's launcher script (manager/run) with stand-ins for the TV parts: a window that closes itself on purpose
(an app opened from its tile, Back, Home) is a normal end; a crash, or webOS closing the window, right after the start is
reported on the TV and keeps the phone page up. A phone page that stops at its start gets a second try."""
import os, subprocess, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

MANAGER = Path(__file__).resolve().parents[1] / "manager"
RUN = (MANAGER / "run").read_text()
# the lines nrui prints when it closes on purpose, as run looks for them
NRUI = (MANAGER / "nrui.c").read_text()
assert 'g_print("%s is open, closing\\n"' in NRUI and 'keycode=%u), closing\\n"' in NRUI

PY = """#!/bin/sh
[ "$1" = --version ] && { echo Python test; exit; }
echo x >> "$RUNDIR/pages"
[ "$(wc -l < "$RUNDIR/pages")" -le "$PAGE_FAILS" ] && { echo "PermissionError: [Errno 13] Permission denied"; exit 1; }
echo http://tv:8792 > "$RUNDIR/url"; echo 0000 > "$RUNDIR/pin"
exec sleep 60
"""
SHIM = """#!/usr/bin/env python3
import os, socket, sys, time
s = socket.socket(socket.AF_UNIX)
s.bind(sys.argv[-1])
time.sleep(float(os.environ["WINDOW_S"]) + .2)
print("xdgshim: " + os.environ["SHIM_LINE"], file=sys.stderr)
print("xdgshim: client closed", file=sys.stderr)
"""
WINDOW = '#!/bin/sh\necho "$NRUI_LINE"\nsleep "$WINDOW_S"\nexit "$NRUI_RC"\n'
TOAST = '#!/bin/sh\necho "$@" >> "$RUNDIR/toast"\n'


def start(line, rc, shim="destroyed", seconds=1, page_fails=0):
    """(exit code, toast text, run/last-error is there) of one start whose window prints line and ends with rc after some
    seconds; the phone page's first page_fails starts fail"""
    with tempfile.TemporaryDirectory(prefix="mc") as td:
        td = Path(td)
        d = td / "io.test"
        for sub in ("bin/py3/bin", "rt/atl", "run", "path", "xdg"):
            (d / sub).mkdir(parents=True)
        files = {"bin/run.sh": RUN.replace("/tmp/atlnr", str(td / "nr")).replace("/tmp/xdg", str(d / "xdg")),
                 "bin/py3/bin/python3": PY, "bin/xdgshim": SHIM, "rt/AppRun": WINDOW, "path/luna-send-pub": TOAST}
        for name, text in files.items():
            (d / name).write_text(text)
            (d / name).chmod(0o755)
        (d / "run/manager.log").write_text("the start before\n")
        env = dict(os.environ, PATH="%s:%s" % (d / "path", os.environ["PATH"]), RUNDIR=str(d / "run"), NRUI_LINE=line,
                   NRUI_RC=str(rc), SHIM_LINE=shim, ATL_FAIL_PAGE_S="1", WINDOW_S=str(seconds), PAGE_FAILS=str(page_fails))
        env.pop("LD_PRELOAD", None)
        r = subprocess.run(["sh", str(d / "bin/run.sh")], env=env, stdout=subprocess.DEVNULL, timeout=40)
        toast = d / "run/toast"
        assert (d / "run/manager.log.prev").read_text() == "the start before\n"
        return r.returncode, toast.read_text() if toast.exists() else "", (d / "run/last-error").exists()


cases = {
    "app opened from its tile": (("Demo is open, closing", 0), None),
    "Back": (("back/exit key (keyval=0x1200003 keycode=420), closing", 0), None),
    "hidden by Home": (("", 0, "9.00 window hidden for 3 s: closing the app"), None),
    "webOS closed the window": (("", 0), "the TV closed the window at once"),
    "crash": (("Segmentation fault", 139), "Segmentation fault"),
    "phone page starts at the second try": (("Demo is open, closing", 0, "destroyed", 9, 1), None),
    "phone page does not start": (("Demo is open, closing", 0, "destroyed", 14, 2), "Permission denied"),
    "crash after an app opened": (("Demo is open, closing", 139), "ATL WebOS could not open"),
}
with ThreadPoolExecutor(len(cases)) as pool:
    results = dict(zip(cases, pool.map(lambda c: start(*c[0]), cases.values())))
for name, (_, message) in cases.items():
    rc, toast, error = results[name]
    if message is None:
        assert (rc, toast, error) == (0, "", False), (name, rc, toast, error)
    else:
        assert rc == (0 if name.startswith("phone page") else 1) and message in toast and error, (name, rc, toast, error)
print("Manager close checks passed")
