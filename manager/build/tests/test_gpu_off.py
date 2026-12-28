#!/usr/bin/env python3
"""When an app draws on the CPU instead of the GPU (run/gpu-off): the real launcher with stand-ins for the runtime and the
display bridge. A GPU failure restarts the app on the CPU; the second in a row turns the GPU off until ATL WebOS or the
TV's software changes. The app's own exception does not count, nor does an app that ends as early on the CPU."""
import os, socket, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

RUN = Path(sys.argv[1] if len(sys.argv) > 1 else
           Path(__file__).resolve().parents[1] / "manager/assets/launcher.sh").read_text()
if "@PRIVATE_STATE@" in RUN:
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "manager"))
    from manager_assets import render
    assets = Path(__file__).resolve().parents[1] / "manager/assets"
    RUN = RUN.replace("@PRIVATE_STATE@\n", (assets / "private-state.sh").read_text()).replace(
        "@LOG_TRIM@\n", (assets / "log-trim.sh").read_text())

SH = os.environ.get("TEST_SH", "sh").split()
APPRUN = """#!/bin/sh
if [ "$ATL_GPU_WL" = 1 ]; then m=gpu; echo "AppRun: TV GL driver /usr/lib/libEGL.so.1: GPU through the Wayland window (Mali-G52) -> ATL_GL=lg"
else m=cpu; echo "AppRun: GPU off for this app -> ATL_GL=sw"; fi
echo $m >> "$T/runs"
python3 -c 'import os, socket; socket.socket(socket.AF_UNIX).connect(os.environ["WAYLAND_DISPLAY"])' || { echo "cannot open display"; : > "$T/ended"; exit 1; }
cat "$T/$m.log"; . "$T/$m.end"; sleep "$S"; : > "$T/ended"; exit "$RC"
"""
SHIM = """#!/usr/bin/env python3
import os, socket, sys, time
ended = os.environ["T"] + "/ended"
if os.path.exists(ended): os.remove(ended)
time.sleep(float(os.environ["SHIM_LATE"]))
if os.path.exists(sys.argv[-1]): os.remove(sys.argv[-1])
s = socket.socket(socket.AF_UNIX)
s.bind(sys.argv[-1])
s.listen(8)
end = time.time() + float(os.environ["SHIM_S"])
while time.time() < end and not os.path.exists(ended): time.sleep(.05)
time.sleep(.3)
"""
TOAST = '#!/bin/sh\nprintf "%s\\n" "$*" >> "$T/toast"\n'
JAVA = ("hacky_uncaught_exception_handler: Thread: DefaultDispatcher-worker-6, Exception: \n%s\n\tat iw2.d(r8-map-id-566deac:56)\n"
        "\tat java.lang.Thread.run(Thread.java:764)\natlskia: text in GTK's font\nI/art(1): System.exit called, status: 10\n")
OWN = JAVA % "java.lang.IllegalStateException: Default FirebaseApp is not initialized in this process org.demo."
EGL = JAVA % "java.lang.RuntimeException: eglCreateWindowSurface failed: EGL_BAD_ALLOC"
GLTHREAD = JAVA % "java.lang.IllegalStateException: no surface\n\tat android.opengl.GLSurfaceView$GLThread.run(GLSurfaceView.java:1)"
FLUSH = "Gdk-Message: Error flushing display: Invalid argument\n"
FINE = ("", 0)


OLD, STAMP = "", "0.1\nTV 1\n"  # run/gpu-off as launchers before this rule wrote it, and as this one does


def play(steps, before=None, limit=60, shim=30, late=0, conf=""):
    """starts one after the other in the same app folder; a step is (GPU outcome, CPU outcome, seconds) or a new version of
    ATL WebOS or the TV's software. Returns (the ways it ran, how many toasts, what the app remembers)"""
    with tempfile.TemporaryDirectory(prefix="go") as td:
        td = Path(td)
        app, manager = td / "io.test.app", td / "io.test"
        for d in (app / "bin", app / "run", manager / "bin", manager / "rt", td / "path", td / "x"):
            d.mkdir(parents=True)
        script = RUN.replace("@MANAGER@", "io.test").replace("M=$(dirname \"$D\")/io.github.sarahahzub.webosatl\n",
                                                             "M=$(dirname \"$D\")/io.test\n")
        for old, new in (("/tmp/xdg", str(td / "x")), ("/tmp/atlnr", str(td / "nr")), ("b - a < 60", "b - a < %s" % limit),
                         ("while sleep 60", "while sleep %s" % limit), ("for t in 5 5 10 20", "for t in 1 1 1"), ("/etc/os-release /proc/version", str(td / "tv"))):
            assert old in script, old
            script = script.replace(old, new)
        for path, text in ((app / "bin/run.sh", script), (manager / "rt/AppRun", APPRUN), (manager / "bin/xdgshim", SHIM),
                           (td / "path/luna-send-pub", TOAST)):
            path.write_text(text)
            path.chmod(0o755)
        (app / "apk.conf").write_text("PKG=org.demo\n" + conf)
        (app / "appinfo.json").write_text('{"title": "Demo"}')
        (app / "app.apk").write_text("")
        versions = {"ATL": lambda v: (manager / "appinfo.json").write_text('{\n  "id": "io.test",\n  "version": "%s"\n}\n' % v),
                    "TV": lambda v: (td / "tv").write_text("TV %s\n" % v)}
        versions["ATL"]("0.1")
        versions["TV"]("1")
        for name, text in (before or {}).items():
            (app / "run" / name).write_text(text)
        env = dict(os.environ, PATH="%s:%s" % (td / "path", os.environ["PATH"]), T=str(td), SHIM_S=str(shim), SHIM_LATE=str(late))
        env.pop("LD_PRELOAD", None)
        env.pop("ATL_GPU_SKIP", None)
        for step in steps:
            if step[0] in versions:
                versions[step[0]](step[1])
                continue
            gpu, cpu, seconds = step
            for name, (log, rc) in (("gpu", gpu), ("cpu", cpu)):
                (td / (name + ".log")).write_text(log)
                (td / (name + ".end")).write_text("S=%s RC=%s\n" % (seconds, rc))
            # the socket of the run before: the bridge leaves it there
            (td / "x/wayland-io-test-app").unlink(missing_ok=True)
            old = socket.socket(socket.AF_UNIX)
            old.bind(str(td / "x/wayland-io-test-app"))
            old.close()
            subprocess.run([*SH, str(app / "bin/run.sh")], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=50)
        toasts = (td / "toast").read_text().count("\n") if (td / "toast").exists() else 0
        left = {n: (app / "run" / n).read_text() for n in ("gpu-off", "gpu-failed") if (app / "run" / n).exists()}
        return (td / "runs").read_text().split(), toasts, left


def step(gpu=FINE, cpu=FINE, seconds=0):
    return gpu, cpu, seconds


SHADER = "Gsk-CRITICAL **: 11:20:07.112: Failed to load shader program: Compilation failure in shader gskgputexture.\n"
CRASH = ("", 139)
BAD = step(CRASH)  # fails on the GPU, runs on the CPU
OFF, FAILED = {"gpu-off": STAMP}, {"gpu-failed": ""}
cases = {  # name: (the starts, what must come out[, more arguments])
    "closed normally": ([step()], (["gpu"], 0, {})),
    "a slow display bridge": ([step()], (["gpu"], 0, {}), dict(late=1)),
    "the app's own exception": ([step((OWN, 10))], (["gpu"], 0, {})),
    "an exception about EGL": ([step((EGL, 10))], (["gpu", "cpu"], 1, FAILED)),
    "an exception on a GL thread": ([step((GLTHREAD, 10))], (["gpu", "cpu"], 1, FAILED)),
    "GTK lost the display": ([step((FLUSH, 1))], (["gpu", "cpu"], 1, FAILED)),
    "both an exception and GTK's": ([step((OWN + FLUSH, 10))], (["gpu", "cpu"], 1, FAILED)),
    "the driver refuses GTK's programs": ([step((SHADER, 0), seconds=4)], (["gpu", "cpu"], 1, FAILED)),
    "refused programs, an OpenGL app": ([step((SHADER, 0), seconds=2.5)], (["gpu"], 0, {}), dict(conf="ENV_ATL_GL=lg\n")),
    "a native crash": ([BAD], (["gpu", "cpu"], 1, FAILED)),
    "a native crash after an exception": ([step((OWN, 139))], (["gpu", "cpu"], 1, FAILED)),
    "a native crash later": ([step(CRASH, seconds=2.5)], (["gpu"], 0, {}), dict(limit=1)),
    "the same crash on the CPU": ([step(CRASH, CRASH)], (["gpu", "cpu"], 1, {})),
    "GTK's error on the CPU too": ([step((FLUSH, 1), (FLUSH, 1))], (["gpu", "cpu"], 1, {})),
    # one failure, then
    "a second failure in a row": ([BAD, BAD, step()], (["gpu", "cpu", "gpu", "cpu", "cpu"], 2, OFF)),
    "a minute on the GPU": ([step(seconds=2.5)], (["gpu"], 0, {}), dict(limit=1, before=FAILED)),
    "a failure after that minute": ([step(seconds=2.5), BAD], (["gpu", "gpu", "cpu"], 1, FAILED), dict(limit=1, before=FAILED)),
    "closed within the minute": ([step()], (["gpu"], 0, FAILED), dict(before=FAILED)),
    # GPU off, then
    "runs on the CPU": ([BAD], (["cpu"], 0, OFF), dict(before=OFF)),
    "own exception on the CPU": ([step(cpu=(OWN, 10))], (["cpu"], 0, {}), dict(before=OFF)),
    "ends later on the CPU": ([step(cpu=CRASH, seconds=2.5)], (["cpu"], 0, OFF), dict(before=OFF, limit=1)),
    "window closed first": ([step(seconds=4)], (["cpu"], 0, OFF), dict(before=OFF, shim=1)),
    "ATL WebOS updated, works": ([("ATL", "0.2"), step(seconds=2.5)], (["gpu"], 0, {}), dict(before=OFF, limit=1)),
    "ATL WebOS updated, fails": ([("ATL", "0.2"), BAD, BAD], (["gpu", "cpu", "cpu"], 1, {"gpu-off": "0.2\nTV 1\n"}), dict(before=OFF)),
    "the TV updated, fails": ([("TV", "2"), BAD, BAD], (["gpu", "cpu", "cpu"], 1, {"gpu-off": "0.1\nTV 2\n"}), dict(before=OFF)),
    "off since an older launcher": ([BAD, BAD], (["gpu", "cpu", "cpu"], 1, OFF), dict(before={"gpu-off": OLD})),
}
with ThreadPoolExecutor(4) as pool:
    results = dict(zip(cases, pool.map(lambda c: play(c[0], **(c[2] if len(c) > 2 else {})), cases.values())))
bad = 0
for name, case in cases.items():
    if results[name] != case[1]:
        bad += 1
        print("FAIL %s: %s; expected %s" % (name, results[name], case[1]))
assert not bad, "%d of %d" % (bad, len(cases))
print("GPU switch checks passed (%d cases)" % len(cases))
