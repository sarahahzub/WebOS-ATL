#!/usr/bin/env python3
"""nrmgr: ATL WebOS without root - the manager's web server (stdlib only, runs jailed as the manager app's user).

While the manager app is open it serves a page on port 8792 (phone or PC on the same network, PIN on the TV screen):
add an Android app (APK by URL or file upload), list and remove the installed ones. Each Android app becomes its own
webOS developer app (io.github.sarahahzub.webosatl.app.<name>): the APK, its icon and a bin/run that starts the manager's shared
runtime (<manager>/rt). The IPK is built here and installed with appInstallService/dev/install through luna-send-pub
(a developer app may install and remove developer apps). Status lines for the TV window go to run/status.txt.
Problem reports (report.py): each app's card has "Get report" (a zip of its last 3 runs' logs, private details
blanked), "Copy summary" and an "Extra logging" switch (stays on until turned off); the TV window shows a QR code of the page (run/qr.png).
"""
import errno
import hashlib
import http.client
import http.server
import json
import os
import random
import re
import secrets
import shutil
import socket
import socketserver
import subprocess
import sys
import threading
import tempfile
import time
import urllib.parse
import urllib.request

D = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))  # the manager app folder
sys.path.insert(0, os.path.join(D, "bin"))
import apkinfo  # noqa: E402
import bundleapk  # noqa: E402
import report  # noqa: E402
import drm_plugins  # noqa: E402
import jail_config  # noqa: E402
import storage_files  # noqa: E402
import tv_lights  # noqa: E402
import wrapper_ipk  # noqa: E402
from storage_files import ART_CACHE  # noqa: E402
from manager_assets import CSS, LOGIN, PAGE, RUN_SH  # noqa: E402

MANAGER_ID = os.path.basename(D)
APPS = os.path.dirname(D)
PREFIX = "io.github.sarahahzub.webosatl.app."
# the earlier IDs (org.webosatl.nr*, then io.github.sarahahzub.webosatl.nr*): this manager can't run their apps, so
# they are listed as leftovers
LEGACY_PREFIXES = ("org.webosatl.nrapp.", "io.github.sarahahzub.webosatl.nrapp.")
LEGACY_MANAGER_IDS = ("org.webosatl.nr", "io.github.sarahahzub.webosatl.nr")
RUN = os.path.join(D, "run")
WORK = os.path.join(RUN, "work")
STATUS = os.path.join(RUN, "status.txt")
LOG = os.path.join(RUN, "nrmgr.log")
PORT = int(os.environ.get("NRMGR_PORT", "8792"))
MAX_APK = 400 << 20
MAX_PLUGIN = 64 << 20
CODE_SITE = "https://go.aftvnews.com/"  # what the Downloader app opens for a code
WEB_PAGE = ("That link opens a web page, not an app file. Open it on your phone or PC, then upload the app here or paste "
            "the link of its download button.")
# The page is plain HTTP on the home network, so what a listener there could pick up is kept short-lived: the PIN
# is new at every start of the manager (shown on the TV), and the login cookie is valid only until the manager
# closes. PIN lockout: the PIN is 4 digits, so 5 wrong PINs in a row lock PIN entry for 10 minutes. The counter is
# kept in run/pin-fails (count and time of the last failure) so a restart doesn't reset it; a correct PIN does.
# The check, the comparison and the count are one step under _pin_lock (pin_attempt): the server is threaded.
PIN_MAX_FAILS = 5
PIN_LOCK_SECONDS = 600
PIN_FAILS_FILE = os.path.join(RUN, "pin-fails")
_pin_lock = threading.Lock()
lock = threading.Lock()
_report_lock = threading.Lock()
busy = {"what": ""}
NAMES = {"set_startup": "preparing an app's startup code", "from_url": "installing from a link", "from_upload": "installing an uploaded APK", "remove_app": "removing an app", "rebuild_app": "updating an app", "storage_move": "moving storage", "claim_usb_drive": "claiming a USB drive", "remove_all_apps": "removing all apps", "remove_legacy": "removing a leftover", "install_plugin": "installing a DRM plugin", "remove_plugin": "removing a DRM plugin"}


def log(*a):
    line = time.strftime("%H:%M:%S ") + " ".join(str(x) for x in a)
    try:
        if os.path.exists(LOG) and os.path.getsize(LOG) > (1 << 20):  # keep it bounded: 1 MB + the previous 1 MB
            os.replace(LOG, LOG + ".1")
        with open(LOG, "a") as f:
            f.write(line + "\n")
    except OSError:
        pass


def status(msg):
    log("status:", msg)
    try:
        lines = open(STATUS).read().splitlines()[-5:] if os.path.exists(STATUS) else []
    except OSError:
        lines = []
    lines.append(time.strftime("%H:%M ") + msg)
    try:
        _publish(STATUS, "\n".join(lines[-6:]) + "\n")
    except OSError as e:  # flash full: the page must still work
        log("status not written:", e)


def tv_ip():
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("1.1.1.1", 53))
        ip = s.getsockname()[0]
        s.close()
        return ip
    except OSError:
        return "?"


_pin = {"v": None}


def _publish(path, data, mode=0o600):
    """Create a fresh, exclusive inode before publishing in a shared directory."""
    fd, tmp = tempfile.mkstemp(dir=os.path.dirname(path), prefix=".atl-")
    try:
        with os.fdopen(fd, "wb") as f:
            if hasattr(data, "read"):
                shutil.copyfileobj(data, f, 1 << 20)
            else:
                f.write(data.encode() if isinstance(data, str) else data)
            f.flush()
            os.fchmod(f.fileno(), mode)
        os.replace(tmp, path)
    finally:
        try:
            os.unlink(tmp)
        except FileNotFoundError:
            pass


def pin():
    """this run's PIN: a new one at the first call of each manager start, written to run/pin for the TV screen"""
    if _pin["v"] is None:
        v = "%04d" % random.SystemRandom().randrange(10000)
        p = os.path.join(RUN, "pin")
        _publish(p, v)
        _pin["v"] = v
    return _pin["v"]


_pin_state = {"n": None, "last": 0.0}


def _pin_state_load():
    """the saved count, read once per manager run (the counter in memory decides after that). No file: no failures.
    A file that cannot be read or parsed counts as a full lock from now, so a storage error never lifts the limit."""
    try:
        with open(PIN_FAILS_FILE) as f:
            n, last = f.read().strip().split()
        return max(0, int(n)), float(last)
    except FileNotFoundError:
        return 0, 0.0
    except (OSError, ValueError) as e:
        log("pin-fails unreadable, PIN entry locked", repr(e))
        return PIN_MAX_FAILS, time.time()


def _pin_state_save(n, last):
    """keep the count across manager restarts; on a write error the counter in memory still enforces the limit"""
    try:
        if n == 0:
            try:
                os.remove(PIN_FAILS_FILE)
            except FileNotFoundError:
                pass
            return
        _publish(PIN_FAILS_FILE, "%d %d" % (n, int(last)))
    except OSError as e:
        log("pin-fails not saved (the limit still holds until the manager closes)", repr(e))


def pin_attempt(given):
    """one PIN attempt: the lock check, the comparison and the count update happen under one lock, so parallel
    requests cannot try more PINs than the limit. Returns ("ok" | "wrong" | "locked", seconds the lock has left)."""
    with _pin_lock:
        if _pin_state["n"] is None:
            _pin_state["n"], _pin_state["last"] = _pin_state_load()
        now = time.time()
        n, last = _pin_state["n"], _pin_state["last"]
        if n >= PIN_MAX_FAILS:
            left = last + PIN_LOCK_SECONDS - now
            if left > 0:
                return "locked", left
            n = 0  # lock expired: the next wrong PIN starts a fresh count
        if secrets.compare_digest(str(given).encode(), pin().encode()):
            _pin_state["n"], _pin_state["last"] = 0, 0.0
            _pin_state_save(0, 0)
            return "ok", 0
        n += 1
        _pin_state["n"], _pin_state["last"] = n, now
        _pin_state_save(n, now)
        return ("locked", PIN_LOCK_SECONDS) if n >= PIN_MAX_FAILS else ("wrong", 0)


def lunapub_until(uri, payload, done, timeout=300, poll=None):
    """subscribe and read replies until done(text so far) is true (the install/remove finished), poll() is true
    (checked every 2 s: luna-send-pub may not flush its replies into a pipe) or the timeout"""
    args = ["luna-send-pub", "-n", "200", "-w", str(int(timeout * 1000)), uri, json.dumps(payload)]
    out = []
    try:
        pr = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              universal_newlines=True, start_new_session=True)
    except Exception as e:
        return "error: %r" % (e,)

    def kill():
        try:
            os.killpg(pr.pid, 9)
        except OSError:
            pass
    t = threading.Timer(timeout, kill)
    t.start()
    if poll:
        def watch():
            hit = None
            while pr.poll() is None:
                time.sleep(2)
                if poll():
                    hit = hit or time.time()
                    if time.time() - hit >= 6:  # files are there; give appinstalld a moment to register the app
                        kill()
                        return
        threading.Thread(target=watch, daemon=True).start()
    try:
        for line in pr.stdout:
            out.append(line)
            if done("".join(out)):
                break
    finally:
        t.cancel()
        kill()
        pr.wait()
    return "".join(out)


def lunapub(uri, payload, n=1, wait_ms=0, timeout=60):
    args = ["luna-send-pub", "-n", str(n)]
    if wait_ms:
        args += ["-w", str(wait_ms)]
    args += [uri, json.dumps(payload)]
    try:
        r = subprocess.run(args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           timeout=timeout, universal_newlines=True)
        return r.stdout
    except Exception as e:
        return "error: %r" % (e,)


# ------------------------------------------------------------------ apps
def app_there(appid):
    """the app is installed. webOS 3 removes only the files that were in the app's package: its folder stays, with the
    run/ of an app that was opened, and often only root may delete that"""
    try:
        names = os.listdir(os.path.join(APPS, appid))
    except (FileNotFoundError, NotADirectoryError):
        return False
    except OSError:
        return True  # not known
    return any(n in names for n in ("appinfo.json", "apk.conf", "app.apk"))


def _run_afresh(appid):
    """an app installed into the folder of a removed one starts without its state, which may be another user's by now"""
    run = os.path.join(APPS, appid, "run")
    old = "%s.old-%d" % (run, time.time())
    try:
        os.rename(run, old)
        os.mkdir(run)
        os.chmod(run, 0o777)
    except OSError as e:
        log("the removed %s's run folder stays in use:" % appid, repr(e))
        return
    shutil.rmtree(old, ignore_errors=True)  # the rest is the app's own: run.sh


def installed():
    out = []
    for d in sorted(os.listdir(APPS)):
        if not d.startswith(PREFIX) or not app_there(d):
            continue
        conf = {}
        try:
            for line in open(os.path.join(APPS, d, "apk.conf")):
                if "=" in line:
                    k, v = line.rstrip("\n").split("=", 1)
                    conf[k] = v
        except OSError:
            pass
        try:
            title = json.load(open(os.path.join(APPS, d, "appinfo.json"))).get("title", d)
        except (OSError, ValueError):
            title = d
        st = read_settings(d)
        try:
            size = os.path.getsize(os.path.join(APPS, d, "app.apk"))
        except OSError:
            size = 0
        out.append({"id": d, "title": title, "pkg": conf.get("PKG", ""), "leanback": conf.get("LEANBACK") == "1",
                    "dpad": st.get("DPAD") or conf.get("DPAD") or "keys",
                    "startup": startup_mode(d),
                    "uhd": "on" if st.get("ENV_ATL_HWDEC_4K") == "1" else "off",
                    "mic": "on" if "ENV_ATL_UGLY_ENABLE_MICROPHONE" in st else "off",
                    "buffers": "small" if st.get("ENV_ATL_SKIA_MALLOC") == "0" else "auto",
                    "cursor": st.get("SOFTCURSOR", "1") != "0", "hw": st.get("HWDEC", "1") != "0", "skia": "off" if st.get("SKIA") == "0" else "gpu",
                    "av": "old" if st.get("ENV_ATL_AV_MODE", "B").upper() != "B" else "new",
                    "mb": round(size / 1048576.0, 1),
                    "ver": app_version(d) or "",
                    "xl": extra_requested(d),
                    "xl_once": not launcher_keeps_extra(d),
                    "usb": app_usb_state(d),
                    "usb_cache_bad": storage_files.usb_cache_has_zero_bytes(os.path.join(APPS, d))})
    return out


def app_version(appid):
    try:
        return json.load(open(os.path.join(APPS, appid, "appinfo.json"))).get("version")
    except (OSError, ValueError):
        return None


# Some TVs do not let the manager write into an app's folder (seen on webOS 4.10). What the page sets for the app then
# waits in run/apps/<app>/, and the app's launcher takes it over at its next start: settings.conf, extra-logging-on or
# -off, gpu-again. A write that works again removes what waited.
def _waiting(appid, name=""):
    return os.path.join(RUN, "apps", appid, name)


def _refused(e):
    return e.errno in (errno.EACCES, errno.EPERM, errno.EROFS)


def folder_facts(path):
    """owner and mode of a folder, for the log and the report"""
    try:
        st = os.stat(path)
        return "%o uid %d gid %d" % (st.st_mode & 0o7777, st.st_uid, st.st_gid)
    except OSError as e:
        return e.strerror or str(e)


def app_folder_facts(appid):
    d = os.path.join(APPS, appid)
    return "%s; run %s; bin %s; manager uid %d" % (folder_facts(d), folder_facts(os.path.join(d, "run")),
                                                   folder_facts(os.path.join(d, "bin")), os.getuid())


def _wait(appid, name, data, e):
    """keep what the app's folder refused (e)"""
    log("%s: %s not written (%s), it waits for the app's next start. Folder: %s" % (appid, name, e, app_folder_facts(appid)))
    d = _waiting(appid)
    if not os.path.isdir(d):
        os.makedirs(d)
        os.chmod(d, 0o777)  # the app, another uid, removes gpu-again
    _publish(_waiting(appid, name), data, 0o644)


def _waited(appid, *names):
    """these no longer wait; without names: nothing does"""
    if not names:
        shutil.rmtree(_waiting(appid), ignore_errors=True)
    for name in names:
        try:
            os.remove(_waiting(appid, name))
            os.rmdir(_waiting(appid))
        except OSError:  # it did not wait, or something else still does
            pass


def _saved(appid, text):
    """the page's message for something saved. An app whose launcher does not look into run/apps needs a new one"""
    if os.path.isdir(_waiting(appid)) and not launcher_takes_over(appid):
        upgrade_launcher_stamp(appid)
        if not launcher_takes_over(appid):
            return "saved. This TV does not let ATL WebOS change the app's files: tap Reinstall on the app once, then it applies"
    return text


def read_settings(appid):
    st = {}
    p = _waiting(appid, "settings.conf")
    try:
        for line in open(p if os.path.exists(p) else os.path.join(APPS, appid, "run", "settings.conf")):
            if "=" in line:
                k, v = line.rstrip("\n").split("=", 1)
                st[k] = v
    except OSError:
        pass
    return st


_settings_lock = threading.RLock()  # the page's requests and an install's preparation write the same file


def set_settings(*args, **changes):
    with _settings_lock:
        return _set_settings(*args, **changes)


def _set_settings(appid, dpad=None, cursor=None, hw=None, skia=None, av=None, startup=None, buffers=None, mic=None, uhd=None):
    if not appid.startswith(PREFIX) or "/" in appid or not os.path.isdir(os.path.join(APPS, appid)):
        return False, "unknown app"
    st = read_settings(appid)
    if startup in ("normal", "speed"):
        st["STARTUP"] = startup
    if uhd == "on":  # sizes above 1080p on the TV's decoder: more memory, too much for some 1.2 GB TVs (AtlHwCaps)
        st["ENV_ATL_HWDEC_4K"] = "1"
    elif uhd == "off":
        st.pop("ENV_ATL_HWDEC_4K", None)
    if mic == "on":  # a USB or the TV's microphone, through the TV's sound server: off unless the user turns it on here
        st["ENV_ATL_UGLY_ENABLE_MICROPHONE"] = "1"
    elif mic == "off":
        st.pop("ENV_ATL_UGLY_ENABLE_MICROPHONE", None)
    if buffers == "small":
        st["ENV_ATL_SKIA_MALLOC"] = "0"
    elif buffers == "auto":
        st.pop("ENV_ATL_SKIA_MALLOC", None)
    if dpad in ("keys", "mouse"):
        st["DPAD"] = dpad
    if cursor is not None:
        st["SOFTCURSOR"] = "1" if cursor else "0"
    if hw is not None:
        st["HWDEC"] = "1" if hw else "0"
    if skia is not None:  # "off", "on" (Skia on the CPU), "gpu" (Skia on the GPU when GTK renders with GL); a bool from older pages
        st["SKIA"] = "gpu" if skia in (True, "on", "gpu") else "0"  # one Skia choice: GPU when possible, else CPU
    # the A/V pipeline: "new" sends the app's sound into the hardware video's pipeline, one clock for both
    # (ATL_AV_MODE=B, atlvdec's Mode B); "old" plays it through PulseAudio beside the video (Mode A). New is the
    # default (general.conf); both are written out, so an app whose launcher predates general.conf gets its choice
    if av == "new":
        st["ENV_ATL_AV_MODE"] = "B"
    elif av == "old":
        st["ENV_ATL_AV_MODE"] = "A"
    st.pop("WEBVIEW", None)  # the old per-app WebView setting: WebViews always run on the TV's engine now
    text = "".join("%s=%s\n" % kv for kv in sorted(st.items()))
    try:
        try:
            _publish(os.path.join(APPS, appid, "run", "settings.conf"), text, 0o644)
            _waited(appid, "settings.conf")
        except OSError as e:
            if not _refused(e):
                raise
            _wait(appid, "settings.conf", text, e)
    except OSError as e:
        return False, "cannot save (%s)" % e
    if skia == "gpu":
        # An explicit GPU selection retries a previous per-app crash fallback.
        try:
            if gpu_again(appid):
                return True, _saved(appid, "GPU drawing will retry on the next launch")
        except OSError:
            return False, "Cannot clear the previous GPU failure"
    return True, _saved(appid, "saved: applies the next time the app starts")


# ---------------------------------------------------------------- general settings (all apps)
# run/general.conf: the page's General settings. Every app's launcher reads its ENV_ lines before those of the app's
# apk.conf and settings.conf, so an app's own setting wins. Written at the manager's start (defaults) and by the page.
GENERAL = os.path.join(RUN, "general.conf")
# memguard: ATLMemoryGuard closes an app when the TV is about to run out of memory (below 10 MB free, or falling fast
# towards it), before webOS restarts the TV. On by default, at 10 MB (the runtime's own level is 20 MB): low enough
# that an app with a burst of memory (4K video) keeps running, still a margin before the TV restarts.
MEMGUARD_MB = 10
GENERAL_DEFAULTS = {"memguard": "on"}


def read_general():
    g = dict(GENERAL_DEFAULTS)
    try:
        for line in open(GENERAL):
            if line.startswith("MEMGUARD="):
                g["memguard"] = "on" if line.strip().endswith("=1") else "off"
    except OSError:
        pass
    return g


def _general_text(g):
    on = g.get("memguard") == "on"
    return ("# written by the ATL WebOS manager (General settings); every app's launcher reads the ENV_ lines\n"
            "# before the app's own settings, so a setting made on an app wins\n"
            "MEMGUARD=%d\n"
            "# the new A/V pipeline (Mode B) for every app; an app set to Old has ENV_ATL_AV_MODE=A of its own\n"
            "ENV_ATL_AV_MODE=B\n"
            "# memory guard: close an app below this many MB free on the TV (0 = never)\n"
            "ENV_ATL_LOWMEM_EXIT_MB=%d\n" % (1 if on else 0, MEMGUARD_MB if on else 0))


def write_general(g):
    text = _general_text(g)
    try:
        if open(GENERAL).read() == text:
            return True
    except OSError:
        pass
    try:
        _publish(GENERAL, text, 0o644)
        return True
    except OSError as e:
        log("general settings not saved:", repr(e))
        return False


def set_general(memguard=None):
    g = read_general()
    if memguard in ("on", "off"):
        g["memguard"] = memguard
    if not write_general(g):
        return False, "cannot save the general settings"
    return True, "saved: applies the next time each app starts"


def installed_density_split(appid):
    """the density split installed with the app (density.apk, apk.conf DENSITY_SPLIT=1) as bytes, or None, so a
    reinstall builds it into the new IPK again: without it the app loses the drawables only that split has"""
    d = os.path.join(APPS, appid)
    try:
        with open(os.path.join(d, "apk.conf")) as f:
            if "DENSITY_SPLIT=1" not in f.read().splitlines():
                return None
        p = os.path.join(d, "density.apk")
        if os.path.islink(p) or not os.path.isfile(p) or os.path.getsize(p) > (64 << 20):
            return None
        with open(p, "rb") as f:
            return f.read()
    except OSError:
        return None


def rebuild_app(appid):
    """build the app's IPK again from its installed APK (new launcher script, icon, splash). The APK is read in
    place: it is in the IPK before the install replaces the app folder. A rebuild invalidates the ART cache
    (new APK), so an app on USB moves home first (rule 2): ART would otherwise recompile onto the USB drive
    and write 0-byte cache files. After the rebuild, launch once and offer the move again."""
    apk = os.path.join(APPS, appid, "app.apk")
    if not appid.startswith(PREFIX) or "/" in appid or not os.path.exists(apk):
        return False, "unknown app"
    on_usb, ok, drive = app_usb_state(appid)
    on_usb = on_usb and os.path.islink(apk)  # only a link of the ART cache left: install_apk drops it
    if on_usb and not ok:
        return False, "this app's data is on the USB drive %s, which is not connected — reconnect it to reinstall" % (drive or "?")
    if on_usb and not helper_moved(appid):
        good, msg = move_app_to_internal(appid)
        if not good:
            return False, "cannot rebuild: the app's data could not be moved back from USB (%s)" % msg
    os.makedirs(WORK, exist_ok=True)
    return install_apk(apk, appid, installed_density_split(appid))


def free_mb():
    try:
        st = os.statvfs(RUN)
        return st.f_bavail * st.f_frsize >> 20
    except OSError:
        return None


def _need_mb(apk, resource_size, nlib, compiled, stored_dex):
    """MB to install and prepare an app. Counted: the IPK in run/work and the app folder (twice the APK; dex stored in it
    is at least two fifths smaller in the IPK), the native libraries and the verified dex the preparation writes
    (prepare_app: what the first start used to add), the shared runtime cache once, and a margin."""
    shared = 0 if _shared_dir_ok(os.path.join(SHARED, _stamp_key(prep_stamp()))) else 10 << 20
    return ((2 * (apk + resource_size) - stored_dex * 2 // 5 + nlib + compiled + shared) >> 20) + 20


def room_for(apk_path, resource_size=0):
    """None if the TV has room to build, install and prepare this APK, else the message for the page"""
    apk = os.path.getsize(apk_path)
    try:
        _libs, nlib, ndex = _apk_parts(apk_path)
        stored = bundleapk.stored_dex(apk_path)
    except Exception:
        nlib, ndex, stored = 0, apk, 0
    need = _need_mb(apk, resource_size, nlib, ndex, stored)
    free = free_mb()
    if free is not None and free < need:
        return ("not enough free space on the TV: this app needs about %d MB once installed and prepared, %d MB free. "
                "Uninstall an app first" % (need, free))
    return None


# ------------------------------------------------------------------ install-time preparation
# An app's first start used to add about its APK's size again: the native libraries unpacked from the APK
# (run/data/app.apk_/lib) and ART's verified dex (run/home/.cache/art/arm: the app's classes.vdex and one copy of the
# runtime's own api-impl/ghax/gstub per app; SimpMusic 53 -> 105 MB). A full flash then failed the start, and a
# library cut short by it (SmartTube libj2v8.so) crashed every later start with SIGBUS. The install now does this
# work, so the space check above sees the real size: the libraries are written under a temporary name and renamed,
# the app's dex is compiled with the same dex2oat-nr call ART makes, and the runtime's jars are compiled once into
# run/artshared/<stamp> and linked from each app's cache. The cache keeps the runtime it was made for in .atl-prep;
# the app's run.sh drops prepared files of another runtime (after a manager update), and ART compiles them again
# as before. Apps installed by an older manager keep their own caches.
RT_JARS = ("api-impl.jar", "ghax.jar", "gstub.jar")
ATLNR = "/tmp/atlnr/atl"
RT_DEX_DIR = ATLNR + "/lib/art/../java/dex/android_translation_layer"
DEX2OAT_ARGS = ["--instruction-set=arm", "--instruction-set-features=-div,-atomic_ldrd_strd,-armv8a", "--host",
                "--boot-image=" + ATLNR + "/lib/art/../java/dex/art/oat/boot.art"]
SHARED = os.path.join(RUN, "artshared")
# run/data/app.apk_/.atl-libs: "<app.apk size> <app.apk mtime> <libraries>", written once every native library is
# unpacked. While it matches, the app's run.sh sets ATL_SKIP_NATIVES_EXTRACTION=1 (ATL otherwise opens the APK and
# walks all of its entries at every start to find libraries to copy).
LIBS_MARKER = ".atl-libs"


def prep_stamp():
    """the runtime a prepared cache belongs to, as the app's run.sh computes it: IMAGE name and boot image sizes"""
    def sz(rel):
        try:
            return str(os.path.getsize(os.path.join(D, "rt", "atl", "lib", "java", "dex", "art", "oat", "arm", rel)))
        except OSError:
            return ""
    try:
        name = open(os.path.join(D, "rt", "IMAGE")).read().strip()
    except OSError:
        name = ""
    return "%s %s %s" % (name, sz("boot.art"), sz("boot.oat"))


def _stamp_key(stamp):
    return hashlib.sha256(stamp.encode()).hexdigest()[:16]


def _art_name(dex_path, ext):
    """ART's cache file name for a dex location: the path without the leading /, / -> @, then @classes.<ext>"""
    return dex_path.lstrip("/").replace("/", "@") + "@classes." + ext


def _apk_parts(apk_path):
    """the native libraries ATL unpacks from the APK as (zip entry, target under the data dir) - armeabi-v7a, then
    armeabi ones not already there, as main.c's two extract_from_apk calls - and the bytes of those libraries and
    of the compiled code: a verify-only vdex holds the APK's dex, or a small part of that for dex ART maps from the APK"""
    import zipfile
    libs, seen, nlib = [], set(), 0
    with zipfile.ZipFile(apk_path) as z:
        infos = z.infolist()
        for pre in ("lib/armeabi-v7a/", "lib/armeabi/"):
            for i in infos:
                if i.filename.startswith(pre) and not i.filename.endswith("/"):
                    if "/" in i.filename[len(pre):] or i.filename[len(pre):] in (".", ".."):
                        continue
                    t = "lib/" + i.filename[len(pre):]
                    if t not in seen:
                        seen.add(t)
                        libs.append((i.filename, t))
                        nlib += i.file_size
        ndex = sum(i.file_size for i in infos if re.match(r"classes\d*\.dex$", i.filename))
    stored = bundleapk.stored_dex(apk_path)
    return libs, nlib, ndex - stored + stored // 20


def _mkdirs_world(path):
    """create path and its missing parents 0777: the app (another uid) adds its own files in them"""
    todo = []
    p = path
    while p and not os.path.isdir(p):
        todo.append(p)
        p = os.path.dirname(p)
    for p in reversed(todo):
        os.mkdir(p)
        os.chmod(p, 0o777)


def _atlnr_ours():
    """True if /tmp/atlnr/atl is (or now is) this manager's runtime: dex2oat-nr and the boot image are found there"""
    rt = os.path.realpath(os.path.join(D, "rt", "atl"))
    try:
        if not os.path.lexists(ATLNR):
            os.makedirs(os.path.dirname(ATLNR), exist_ok=True)
            os.symlink(os.path.join(D, "rt", "atl"), ATLNR)
    except OSError:
        pass
    return os.path.realpath(ATLNR) == rt


def _profile_for_app(data, apk):
    """Translate bare DEX names in an Android P (010) profile for ATL's app.apk.
    Leave other formats and already qualified names unchanged. Reject partial rewrites."""
    import re
    import struct
    import zlib
    if not data.startswith(b"pro\x00010\x00") or len(data) < 17:
        return data
    count, size, compressed = struct.unpack_from("<BII", data, 8)
    if not count or not 0 < size <= 16 << 20 or compressed != len(data) - 17:
        return data
    try:
        stream = zlib.decompressobj()
        body = stream.decompress(data[17:], size + 1)
        if len(body) != size or not stream.eof or stream.unused_data:
            return data
        out = bytearray()
        pos = 0
        seen = set()
        for _ in range(count):
            length, _, _, crc, _ = struct.unpack_from("<HHIII", body, pos)
            end = pos + 16 + length
            key = body[pos + 16:end]
            if end > size or not re.fullmatch(rb"classes(?:[2-9]|[1-9][0-9]+)?\.dex", key):
                return data
            if key in seen or apk.getinfo(key.decode("ascii")).CRC != crc:
                return data
            seen.add(key)
            qualified = b"app.apk" if key == b"classes.dex" else b"app.apk!" + key
            out.extend(struct.pack("<H", len(qualified)))
            out.extend(body[pos + 2:pos + 16])
            out.extend(qualified)
            pos = end
        out.extend(body[pos:])
        packed = zlib.compress(out)
        return data[:9] + struct.pack("<II", len(out), len(packed)) + packed
    except (KeyError, struct.error, zlib.error):
        return data


def _baseline_profile(apk_path, speed=False):
    """the APK's baseline profile (assets/dexopt/baseline.prof, AGP 7+: the classes and methods its start runs)
    unpacked into WORK, or None"""
    import zipfile
    try:
        with zipfile.ZipFile(apk_path) as z:
            info = z.getinfo("assets/dexopt/baseline.prof")
            if info.file_size > (16 << 20):
                return None
            data = z.read(info)
            if speed:
                renamed = _profile_for_app(data, z)
                if renamed == data:
                    return None
                data = renamed
    except (KeyError, OSError, zipfile.BadZipFile):
        return None
    if not data.startswith(b"pro\0") or len(data) > (16 << 20):
        return None
    os.makedirs(WORK, exist_ok=True)
    p = os.path.join(WORK, "baseline-%d.prof" % threading.get_ident())
    with open(p, "wb") as f:
        f.write(data)
    return p


def startup_mode(appid):
    """what the user chose; else "speed" on a TV with 2 GB of RAM or more: the profile's methods compiled ahead (13 MB for
    a 42 MB APK). Without it they run in the interpreter first, a late frame here and there in the first half minute"""
    mode = read_settings(appid).get("STARTUP")
    if mode in ("normal", "speed"):
        return mode
    try:
        with open("/proc/meminfo") as f:
            return "speed" if int(f.readline().split()[1]) >= 1800000 else "normal"
    except (OSError, ValueError, IndexError):
        return "normal"


def set_startup(appid, mode):
    """Prepare an alternate cache before replacing anything. Keep the old one on failure."""
    import tempfile
    if not re.fullmatch(re.escape(PREFIX) + r"[A-Za-z0-9._-]+", appid) or mode not in ("normal", "speed"):
        return False, "Invalid app or mode"
    d = os.path.join(APPS, appid)
    apk = os.path.join(d, "app.apk")
    cache = os.path.join(d, ART_CACHE)
    if not os.path.isfile(apk) or os.path.islink(apk) or os.path.islink(cache):
        return False, "Move this app to internal storage first"
    if _app_running(appid) or not _atlnr_ours():
        return False, "Close the app before changing startup"
    if _cache_stale(appid, prep_stamp()):
        return False, "Leave the manager open to finish preparing this app, then retry"
    _, _, dex = _apk_parts(apk)
    need = (dex >> 20) + 64
    if (free_mb() or 0) < need:
        return False, "Need %d MB free to prepare the new cache" % need
    prof = _baseline_profile(apk, mode == "speed")
    if not prof and mode == "speed":
        return False, "No compatible baseline profile in this APK"
    try:
        status("Preparing startup code for " + appid)
        with tempfile.TemporaryDirectory(dir=WORK) as temp:
            if not _dex2oat(apk, temp, prof) or (free_mb() or 0) < 20:
                return False, "Compilation failed or space is low. Previous cache kept"
            if _app_running(appid) or not _atlnr_ours():
                return False, "App started during preparation. Previous cache kept"
            names = [_art_name(apk, ext) for ext in ("vdex", "dex")]
            # Existing cache files may be mapped by an app. Replace inodes, never truncate.
            for name in names:
                dst = os.path.join(cache, name)
                if os.path.isfile(dst):
                    os.link(dst, os.path.join(temp, name + ".old"), follow_symlinks=False)
            installed = []
            try:
                for name in names:
                    os.replace(os.path.join(temp, name), os.path.join(cache, name))
                    installed.append(name)
                ok, msg = set_settings(appid, startup=mode)
                if not ok:
                    raise OSError(msg)
            except OSError:
                for name in installed:
                    old = os.path.join(temp, name + ".old")
                    dst = os.path.join(cache, name)
                    if os.path.lexists(old):
                        os.replace(old, dst)
                    else:
                        os.remove(dst)
                raise
        return True, "Startup code ready for the next launch"
    finally:
        if prof:
            os.remove(prof)
        status("Startup preparation finished")


def _dex2oat(dex_path, out_dir, profile=None):
    """compile one dex location into out_dir the way ART does at the first start (dex2oat-nr: verify filter; with
    a profile, speed-profile: the profile's methods are compiled to machine code, the rest is verified);
    True when both files are there, else nothing is left behind"""
    oat = os.path.join(out_dir, _art_name(dex_path, "dex"))
    vdex = os.path.join(out_dir, _art_name(dex_path, "vdex"))
    try:
        r = subprocess.run(["sh", ATLNR + "/bin/dex2oat-nr", "--dex-file=" + dex_path, "--oat-file=" + oat] + DEX2OAT_ARGS +
                           (["--profile-file=" + profile] if profile else []),
                           env={"PATH": "/usr/bin:/bin", "HOME": WORK}, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, timeout=600)
        ok = r.returncode == 0 and os.path.getsize(oat) > 0 and os.path.getsize(vdex) > 0
        if not ok:
            log("dex2oat", dex_path, "rc", r.returncode, r.stdout.decode("utf-8", "replace")[-400:])
    except (OSError, subprocess.SubprocessError) as e:
        log("dex2oat", dex_path, repr(e))
        ok = False
    if not ok:
        for f in (oat, vdex):
            try:
                os.remove(f)
            except OSError:
                pass
        return False
    for f in (oat, vdex):
        os.chmod(f, 0o644)
    return True


def _shared_dir_ok(d):
    try:
        return all(os.path.getsize(os.path.join(d, _art_name(RT_DEX_DIR + "/" + j, e))) > 0
                   for j in RT_JARS for e in ("dex", "vdex"))
    except OSError:
        return False


def _shared_rt(stamp):
    """run/artshared/<stamp key>: the runtime's jars compiled once for every app prepared under this runtime (older
    stamps are removed: their apps' run.sh drops the links and ART compiles again). None if it cannot be made."""
    key = _stamp_key(stamp)
    d = os.path.join(SHARED, key)
    if _shared_dir_ok(d):
        return d
    try:
        os.makedirs(SHARED, exist_ok=True)
        for n in os.listdir(SHARED):
            if n != key:
                storage_files.remove_tree(os.path.join(SHARED, n))
        tmp = d + ".tmp"
        storage_files.remove_tree(tmp)
        os.makedirs(tmp)
        for j in RT_JARS:
            if not _dex2oat(RT_DEX_DIR + "/" + j, tmp):
                storage_files.remove_tree(tmp)
                return None
        os.chmod(tmp, 0o755)
        os.rename(tmp, d)
        return d
    except OSError as e:
        log("shared runtime cache:", repr(e))
        return None


def _drop_stale_cache(cache):
    """prepare_app runs right after an install wrote app.apk, so a cache already there belongs to the previous
    app.apk (or runtime): ART would compile it again at the next start, verify-only. It goes now and is compiled
    here (with the baseline profile). A cache on USB (a symlink) is left alone. True if it was removed."""
    if os.path.islink(cache) or not os.path.isdir(cache):
        return False
    try:
        for n in os.listdir(cache):
            p = os.path.join(cache, n)
            if os.path.islink(p) or os.path.isfile(p):
                os.remove(p)
        os.rmdir(cache)
    except OSError as e:
        log("prepare: stale ART cache", cache, repr(e))
    return not os.path.lexists(cache)


def prepare_app(appid):
    """do the first start's disk work at install: native libraries, the app's verified dex, links to the shared
    runtime cache. Returns a short report; best effort (whatever is left, ART does at the first start as before)."""
    d = os.path.join(APPS, appid)
    apk = os.path.join(d, "app.apk")
    if os.path.islink(apk) or not os.path.isfile(apk):
        return "skipped (app.apk is not in the app folder)"
    t0 = time.time()
    done = []
    _ndex = 0
    try:
        libs, nlib, _ndex = _apk_parts(apk)
        # After migration the manager must not recreate public staging
        # directories. ATL extracts changed libraries under the app UID.
        if os.path.lexists(os.path.join(d, "run", "private")):
            done.append("native libraries managed by the app")
        else:
            data = os.path.join(d, "run", "data", "app.apk_")
            marker = os.path.join(data, LIBS_MARKER)
            try:
                os.remove(marker)
            except OSError:
                pass
            n = 0
            if libs:
                import zipfile
                with zipfile.ZipFile(apk) as z:
                    for name, target in libs:
                        dst = os.path.join(data, target)
                        # a library of an earlier version of the app (same folder, new app.apk) is written again
                        if os.path.isfile(dst) and not os.path.islink(dst) and os.path.getsize(dst) == z.getinfo(name).file_size:
                            continue
                        _mkdirs_world(os.path.dirname(dst))
                        with z.open(name) as src:
                            _publish(dst, src, 0o755)
                        n += 1
            # every library is there: run.sh then starts ATL with ATL_SKIP_NATIVES_EXTRACTION=1 while app.apk is this one
            _mkdirs_world(data)
            st = os.stat(apk)
            _publish(marker, "%d %d %d\n" % (st.st_size, int(st.st_mtime), len(libs)), 0o644)
            done.append("%d libraries (%d MB)" % (n, nlib >> 20))
    except Exception as e:
        log("prepare", appid, "libraries:", repr(e))
        done.append("libraries failed (%s)" % e)
    cache = os.path.join(d, ART_CACHE)
    if _drop_stale_cache(cache):
        done.append("ART cache of another runtime removed")
    if os.path.lexists(cache):
        done.append("ART cache already there")
    elif not _atlnr_ours():
        done.append("ART cache left to the first start (/tmp/atlnr/atl is another runtime)")
    else:
        try:
            stamp = prep_stamp()
            _mkdirs_world(cache)
            # the start's code compiled ahead (baseline profile): Flow's main thread ran its start 12 s in the
            # interpreter on a 1.2 GB TV. Without a profile, or if dex2oat rejects it, verify-only as before.
            speed = startup_mode(appid) == "speed"
            prof = _baseline_profile(apk, True) if speed and (free_mb() or 0) >= (_ndex >> 20) + 64 else None
            if not prof:
                if speed:
                    set_settings(appid, startup="normal")
                prof = _baseline_profile(apk)
            try:
                if prof and _dex2oat(apk, cache, prof):
                    done.append("app dex compiled (start code from its baseline profile)")
                else:
                    if speed:
                        set_settings(appid, startup="normal")
                    if _dex2oat(apk, cache):
                        done.append("app dex compiled")
            finally:
                if prof:
                    try:
                        os.remove(prof)
                    except OSError:
                        pass
            shared = _shared_rt(stamp)
            if shared:
                for j in RT_JARS:
                    for e in ("dex", "vdex"):
                        n = _art_name(RT_DEX_DIR + "/" + j, e)
                        os.symlink(os.path.join(shared, n), os.path.join(cache, n))
                done.append("runtime cache shared")
            with open(os.path.join(cache, ".atl-prep"), "w") as f:
                f.write(stamp)
            os.chmod(os.path.join(cache, ".atl-prep"), 0o644)
        except Exception as e:
            log("prepare", appid, "ART cache:", repr(e))
            done.append("ART cache failed (%s)" % e)
    msg = ", ".join(done) + " in %.0f s" % (time.time() - t0)
    log("prepare", appid, msg)
    return msg


def _app_running(appid):
    """True while the app's last start in run/runs.log has no end line (the launcher writes both)"""
    try:
        with open(os.path.join(APPS, appid, "run", "runs.log")) as f:
            last = json.loads([l for l in f.read().splitlines() if l.strip()][-1])
        # a start from before the TV was restarted (power cut) never got its end line
        boot = time.time() - report._uptime()
        return last.get("ev") == "start" and last.get("t", boot) > boot - 600
    except (OSError, IndexError, ValueError, AttributeError, TypeError):
        return False


def _cache_stale(appid, stamp):
    """an app's ART cache that is not the manager's prepared one for this runtime: missing, made by ART itself at a
    start (no .atl-prep: verify-only, its own copy of the runtime's jars), or prepared for another runtime"""
    cache = os.path.join(APPS, appid, ART_CACHE)
    if os.path.islink(cache):
        return False  # on USB: moved as it is
    try:
        return open(os.path.join(cache, ".atl-prep")).read() != stamp
    except OSError:
        return True


def refresh_stale_caches():
    """after a manager update (a new runtime) every app's compiled code is stale: ART compiled it again at the app's
    next start, verify-only, 10-15 s more on that start (SmartTube 20.5 s instead of 7.4 s on a 1.2 GB TV). The
    manager does that work instead, one app at a time while it is open and idle, the way an install does (start
    code from the baseline profile, the runtime's jars shared). Apps that are running are left for later."""
    try:
        up = [a["id"] for a in installed() if not helper_moved(a["id"]) and upgrade_launcher_stamp(a["id"])]
        if up:
            log("launchers updated (boot image size check, decoder capabilities, general settings):", " ".join(up))
    except Exception as e:  # noqa: BLE001 - never stops the cache refresh
        log("launchers:", repr(e))
    time.sleep(20)  # delay heavy work, never the launcher privacy update
    try:
        up = ["%s (%s)" % (a["id"], ", ".join(h)) for a in installed() for h in [upgrade_app_helpers(a["id"])] if h]
        if up:
            log("helpers updated from the manager:", " ".join(up))
    except Exception as e:  # noqa: BLE001 - never stops the cache refresh
        log("helpers:", repr(e))
    if not _atlnr_ours():
        log("refresh: /tmp/atlnr/atl is another runtime; compiled code left to the apps' starts")
        return
    stamp = prep_stamp()
    for a in installed():
        appid = a["id"]
        # The launcher checks the runtime stamp and ART validates dex checksums.
        # With a companion link prepare_app cannot rebuild what we delete here.
        if helper_moved(appid) or not _cache_stale(appid, stamp) or _app_running(appid):
            continue
        if not lock.acquire(timeout=600):
            return
        try:
            busy["what"] = "preparing %s after the update" % a.get("title", appid)
            status("preparing %s after the update (compiling its code)" % a.get("title", appid))
            cache = os.path.join(APPS, appid, ART_CACHE)
            if os.path.isdir(cache) and not os.path.islink(cache):
                for n in os.listdir(cache):
                    p = os.path.join(cache, n)
                    try:
                        if os.path.islink(p) or os.path.isfile(p):
                            os.remove(p)
                    except OSError:
                        pass
                try:
                    os.rmdir(cache)
                except OSError:
                    pass
            if os.path.lexists(cache):
                log("refresh", appid, "old ART cache could not be removed; left to the app's start")
                continue
            msg = prepare_app(appid)
            status("prepared %s: %s" % (a.get("title", appid), msg))
        except Exception as e:
            log("refresh", appid, repr(e))
        finally:
            busy["what"] = ""
            lock.release()
    status("ready: %d apps installed" % len(installed()))


# ------------------------------------------------------------------ USB storage
# A FAT32/exFAT/NTFS USB stick that webOS mounts itself under USB_ROOT (<dev>/<part>, default
# /tmp/usb) is visible inside a dev-app jail only when the app ships LG's signed jail config
# (jail_app.conf + jail_app.conf.sig, with mountusbdir on) in its own folder — see jail_files()
# below. Only app.apk and the built ART cache (run/home/.cache/art/arm) move: plain files, read
# only once built. run/private (the app's data and home) and the runtime rt/ stay internal — they need symlinks,
# FIFOs and permissions these filesystems cannot hold, and ART writing straight onto USB makes
# 0-byte cache files. Data lives in <drive>/webosatl/<appid>/, identified by
# webosatl/.webosatl-id. The manager can't mount anything itself (no CAP_SYS_ADMIN in the jail).
# If the drive is missing the links dangle, and the manager refuses to start or rebuild the app
# rather than run it on an empty data dir.
USB_ROOT = "/tmp/usb"
USB_DIR = "webosatl"
USB_ID_FILE = ".webosatl-id"
USB_CONF = os.path.join(RUN, "usb.conf")
_usb_cache = {"at": 0, "drives": []}


def _usb_probe(mount):
    """True if plain files can be written here (write, read back, rename, delete). FAT32/exFAT/NTFS
    hold no symlinks or FIFOs, so those are not probed — only app.apk and the built ART cache move,
    and both are plain files. Probes in a temp dir and cleans up."""
    probe = os.path.join(mount, ".webosatl-probe-%d" % os.getpid())
    try:
        os.mkdir(probe)
        p = os.path.join(probe, "w")
        with open(p, "w") as f:
            f.write("webosatl")
        if open(p).read() != "webosatl":
            return False
        q = os.path.join(probe, "r")
        os.rename(p, q)
        if open(q).read() != "webosatl":
            return False
        os.remove(q)
        return True
    except OSError:
        return False
    finally:
        shutil.rmtree(probe, ignore_errors=True)


def _usb_fstype(mount):
    """filesystem type of a mount point, from /proc/mounts (best effort)"""
    try:
        for line in open("/proc/mounts"):
            parts = line.split()
            if len(parts) >= 3 and parts[1] == mount:
                return parts[2]
    except OSError:
        pass
    return None


def _usb_free_mb(path):
    try:
        st = os.statvfs(path)
        return st.f_bavail * st.f_frsize >> 20
    except OSError:
        return None


def detect_usb_drives(fresh=False):
    """partitions under USB_ROOT, with writability, fs, free MB and marker id.
    Cached 30 s (the page polls every 3 s); move actions call with fresh=True."""
    if not fresh and time.time() - _usb_cache["at"] < 30:
        return _usb_cache["drives"]
    drives = []
    try:
        devs = sorted(os.listdir(USB_ROOT))
    except OSError:
        devs = []
    for dev in devs:
        devpath = os.path.join(USB_ROOT, dev)
        if not os.path.isdir(devpath):
            continue
        try:
            parts = sorted(os.listdir(devpath))
        except OSError:
            continue
        for part in parts:
            mount = os.path.join(devpath, part)
            if not os.path.isdir(mount):
                continue
            fstype = _usb_fstype(mount)
            free = _usb_free_mb(mount)
            try:
                mounted = os.stat(mount).st_dev != os.stat(os.path.dirname(mount)).st_dev
            except OSError:
                mounted = False
            try:
                marker = open(os.path.join(mount, USB_DIR, USB_ID_FILE)).read().strip()
            except OSError:
                marker = None
            usable, reason = False, ""
            if free is None:
                reason = "not a mount / not readable"
            elif _usb_probe(mount):
                usable = True
            else:
                reason = "cannot write here (is the drive mounted?)"
            drives.append({"dev": dev, "part": part, "mount": mount, "fstype": fstype or "?",
                           "free_mb": free, "usable": usable, "reason": reason, "id": marker,
                           "mounted": mounted})
    _usb_cache.update({"at": time.time(), "drives": drives})
    return drives


def _usb_conf_id():
    try:
        for line in open(USB_CONF):
            if line.startswith("ID="):
                return line.strip()[3:]
    except OSError:
        pass
    return None


def _usb_write_conf(drive_id):
    _publish(USB_CONF, "ID=%s\n" % drive_id, 0o644)


def atl_usb_drive(fresh=False):
    """the USB drive the manager uses for app data: the one whose marker id is in run/usb.conf, else the only
    usable drive, else the first usable drive that already has a marker. None if there is no usable drive or the
    claimed drive is not connected (several usable drives with no claim need the user to pick one)."""
    drives = detect_usb_drives(fresh=fresh)
    usable = [d for d in drives if d["usable"]]
    if not usable:
        return None
    want = _usb_conf_id()
    if want:
        for d in usable:
            if d["id"] == want:
                return d
        return None
    if len(usable) == 1:
        return usable[0]
    for d in usable:
        if d["id"]:
            return d
    return None


def _chmod_best_effort(path, mode):
    """chmod a path on a USB drive, best-effort (D2): FAT32/exFAT/NTFS have no permission
    bits to set, and the unprivileged manager (uid 6107) gets EPERM trying — so try it,
    log at debug level when the filesystem refuses it, and CONTINUE. Never fail a move
    or a claim because a chmod failed. Harmless where the filesystem supports chmod."""
    try:
        os.chmod(path, mode)
    except OSError as e:
        log("usb: chmod %s %o not supported (%s) — continuing" % (path, mode, e))


def claim_usb_drive(mount):
    """make a drive the ATL drive: write the marker (a random id) under <mount>/webosatl/ and record it in
    run/usb.conf, so the drive is found again under any USB_ROOT path."""
    drives = detect_usb_drives(fresh=True)
    d = next((x for x in drives if x["mount"] == mount), None)
    if not d:
        return False, "no such USB drive"
    if not d["usable"]:
        return False, "that drive cannot be used: %s" % (d["reason"] or "not usable")
    udir = os.path.join(mount, USB_DIR)
    try:
        os.makedirs(udir, exist_ok=True)
    except OSError as e:
        return False, "cannot use %s (%s)" % (mount, e)
    _chmod_best_effort(udir, 0o777)
    drive_id = d["id"]
    if not drive_id:
        drive_id = secrets.token_hex(8)
        try:
            with open(os.path.join(udir, USB_ID_FILE), "w") as f:
                f.write(drive_id + "\n")
            _chmod_best_effort(os.path.join(udir, USB_ID_FILE), 0o644)
        except OSError as e:
            return False, "cannot write the marker (%s)" % e
    try:
        _usb_write_conf(drive_id)
    except OSError as e:
        return False, "cannot save (%s)" % e
    status("USB drive %s is now the app-data drive" % mount)
    cleanup_helper_sync()  # the uninstall helper now expects USB data
    return True, "USB drive %s is now used for app data" % mount


def jail_files():
    return jail_config.jail_files(D, RUN, log)


def _usb_app_dir(drive, appid):
    return os.path.join(drive["mount"], USB_DIR, appid)


def _relink_usb(d):
    """a stick plugged in again can get another device name (sda1 -> sdb1): the app's links follow it when the
    claimed drive holds the same path"""
    root = USB_ROOT.rstrip("/") + "/"
    for p in (os.path.join(d, "app.apk"), os.path.join(d, ART_CACHE)):
        try:
            if not os.path.islink(p) or os.path.exists(p):
                continue
            rest = os.readlink(p)
            if not rest.startswith(root):
                continue
            drive = atl_usb_drive()
            new = drive and os.path.join(drive["mount"], *rest[len(root):].split("/")[2:])
            if not new or not os.path.exists(new):
                continue
            tmp = "%s.relink-%d" % (p, threading.get_ident())
            os.symlink(new, tmp)
            os.replace(tmp, p)
            log("USB drive has a new name:", p, "->", new)
        except OSError as e:
            log("relink", p, repr(e))


def app_usb_state(appid):
    """(on_usb, ok, drive) for one app: on_usb if its APK or its ART cache is a symlink under USB_ROOT,
    ok if every such symlink still resolves (the drive is connected), drive is the
    <USB_ROOT>/<dev>/<part> mount or None."""
    d = os.path.join(APPS, appid)
    _relink_usb(d)
    on_usb, ok, drive = False, True, None
    root_parts = [p for p in USB_ROOT.split(os.sep) if p]
    for p in (os.path.join(d, "app.apk"), os.path.join(d, ART_CACHE)):
        if os.path.islink(p):
            on_usb = True
            target = os.path.realpath(p)
            if not os.path.exists(target):
                ok = False
            parts = target.split(os.sep)
            if len(parts) >= len(root_parts) + 3 and parts[1:1 + len(root_parts)] == root_parts:
                drive = "/" + "/".join(parts[1:1 + len(root_parts) + 2])
    return on_usb, ok, drive


def move_app_to_usb(appid):
    """move a wrapper app's APK and its built ART cache (run/home/.cache/art/arm) to the USB drive,
    leaving symlinks. Only a complete cache moves (rule 1): the app must have launched at least once
    since its last install or rebuild, and classes.vdex must exist and not be empty. The APK is the
    big one; the cache is read-only once built. run/private and the runtime stay internal."""
    if helper_moved(appid):
        return False, "Use ATL USB Storage to restore this app"
    if not appid.startswith(PREFIX) or "/" in appid or not os.path.isdir(os.path.join(APPS, appid)):
        return False, "unknown app"
    drive = atl_usb_drive(fresh=True)
    if not drive:
        return False, "no USB drive is connected (plug in a USB stick and pick it in Storage)"
    _jail, jail_reason = jail_files()
    if not _jail:
        return False, "cannot move to USB: %s" % jail_reason
    d = os.path.join(APPS, appid)
    if not os.access(d, os.W_OK):
        # apps installed by old managers have a root-owned 0755 folder, so app.apk can't be renamed into
        # place. Rebuilding the app (Rebuild on its card) fixes the folder. Refuse now rather than fail
        # halfway through the move.
        return False, ("cannot move: this app's folder is not writable by the manager (installed before "
                       "0.1.9) — rebuild the app from its card first, then retry the move")
    if not storage_files.art_cache_complete(d):
        return False, ("cannot move yet: launch the app once first so its ART cache is built on internal "
                       "storage (the cache must hold a non-empty classes.vdex)")
    udir = _usb_app_dir(drive, appid)
    try:
        os.makedirs(udir, exist_ok=True)
    except OSError as e:
        return False, "cannot use the USB drive (%s)" % e
    _chmod_best_effort(udir, 0o777)
    need = 0
    apk = os.path.join(d, "app.apk")
    if os.path.isfile(apk) and not os.path.islink(apk):
        need += os.path.getsize(apk)
    cache = os.path.join(d, ART_CACHE)
    if os.path.isdir(cache) and not os.path.islink(cache):
        need += storage_files.tree_stats(cache)[1]
    free = _usb_free_mb(drive["mount"])
    if free is not None and (need >> 20) + 5 > free:
        return False, "not enough room on the USB drive (needs about %d MB, %d MB free)" % ((need >> 20) + 5, free)
    msgs, staged = [], []
    try:
        for label, srcp, dst in (("app.apk", apk, os.path.join(udir, "app.apk")),
                                 ("ART cache", cache, os.path.join(udir, "art-arm"))):
            good, msg = storage_files.stage_move(srcp, dst, staged, log)
            msgs.append("%s: %s" % (label, msg))
            if not good:
                return False, "; ".join(msgs)
        ok, reason = storage_files.switch_moves(staged)
        if not ok:
            msgs.append(reason)
            cleanup_helper_sync()
    finally:
        for original, copy in staged:
            if not os.path.islink(original) and os.path.exists(original):
                storage_files.remove_tree(copy)
    if ok:
        # record which runtime this cache was built against: a manager update replaces rt/ and
        # invalidates it, and the startup check moves the app home first (rule 2)
        try:
            ident = storage_files.runtime_identity(D)
            if ident:
                with open(os.path.join(d, "run", "usb-rt-identity"), "w") as f:
                    f.write(ident + "\n")
        except OSError:
            pass
        status("moved %s to the USB drive" % appid)
        cleanup_helper_sync()
        return True, "moved to the USB drive (%s)" % "; ".join(msgs)
    return False, "; ".join(msgs)


def _app_uid(d):
    """the uid the wrapper app runs as, read off a file the app itself created: ART's cache parent
    (run/home/.cache/art), its start log (run/runs.log, written by the launcher as the app uid), or
    its home/data dirs (created by the launcher). The manager does NOT know the app uid from the
    install path — build_ipk only records the manager's own uid — so these app-created files are
    the only in-tree evidence. None when no such file exists, or every candidate is owned by the
    manager itself or root (an installer-owned tree the app never wrote to): the caller must then
    say so loudly instead of chowning blind."""
    mgr_uid = os.getuid()
    for rel in (os.path.join("run", "home", ".cache", "art"),
                os.path.join("run", "runs.log"),
                os.path.join("run", "home"),
                os.path.join("run", "data")):
        try:
            uid = os.stat(os.path.join(d, rel)).st_uid
        except OSError:
            continue
        if uid not in (0, mgr_uid):
            return uid
    return None


def _chown_app_tree(path, uid, appid):
    """chown a file restored by move-back (or a dir tree, recursively) to the app's uid, so ART
    running as the app can chmod and recompile its own cache afterwards. True on success. On
    failure logs LOUDLY and returns False (the manager is unprivileged, so this can EPERM — the
    files stay manager-owned). move_app_to_internal then repairs the restored ART cache
    instead (see _repair_restored_cache): the old delete-and-relaunch remedy does NOT
    work as stated, because the app cannot create files in a 0755
    manager-owned directory (C2 proved it live, 3/3 compiles failing either way).
    Never raises."""
    try:
        if os.path.isdir(path) and not os.path.islink(path):
            for root, _dirs, files in os.walk(path):
                os.chown(root, uid, -1)
                for name in files:
                    os.chown(os.path.join(root, name), uid, -1)
        else:
            os.chown(path, uid, -1)
        return True
    except OSError as e:
        log("move-back: WARNING cannot chown %s to the app uid %d for %s (%s) — restored files stay "
            "owned by the manager (uid %d); move-back repairs the restored ART cache instead "
            "(recompile outputs removed, cache directories made writable — see _repair_restored_cache)"
            % (path, uid, appid, e, os.getuid()))
        return False


def _repair_restored_cache(cache_dir, appid):
    """Repair a restored ART cache the manager could not chown to the app uid (7b): the
    manager-owned cache can never recompile as-is — dex2oat fails on chmod of an existing
    manager-owned .dex (EPERM, leaving 0-byte files), and fails on create once they are
    deleted (the cache dir is 0755 manager-owned, the app is a different uid). So:
    (a) delete any 0-byte files in the restored cache; (b) delete the regenerable *.dex
    outputs — NOT *.vdex, which are inputs dex2oat reuses (deleting them would force full
    re-verification); only a fresh file created by the app itself can be chmodded by
    dex2oat, proven by C1's privileged-chown recovery (3 compiles, 0 fails, exact sizes)
    and by first-launch cache builds as the app uid; (c) chmod the restored cache
    DIRECTORIES 0777 via the tolerant _chmod_tree_world so the app uid can create the
    fresh files. Returns (n_zero, n_dex) removed. Never raises."""
    n_zero = n_dex = 0
    for root, _dirs, files in os.walk(cache_dir):
        for name in files:
            p = os.path.join(root, name)
            try:
                if os.path.getsize(p) == 0:
                    os.remove(p)
                    n_zero += 1
                    continue
                if name.endswith(".dex"):
                    os.remove(p)
                    n_dex += 1
            except OSError:
                pass
    storage_files.chmod_tree_world(cache_dir)
    log("move-back: repaired restored ART cache %s for %s (removed %d 0-byte files and %d .dex "
        "outputs; .vdex files kept; cache directories made world-writable so ART rebuilds the "
        "outputs as the app on next launch)" % (cache_dir, appid, n_zero, n_dex))
    return n_zero, n_dex


def move_app_to_internal(appid):
    """move a wrapper app's APK and ART cache back from the USB drive to flash, then hand the
    restored files to the app's uid (see _app_uid/_chown_app_tree): a move-back that leaves
    manager-owned files makes the app's next ART recompile fail with EPERM (C's stale-cache
    finding (c)). When the chown fails (or the app uid is unknown, so no chown was
    attempted), the restored ART cache is repaired instead (_repair_restored_cache):
    its regenerable .dex outputs are removed and its directories made writable, so ART
    rebuilds them as the app on next launch. When the chown succeeds the .dex files are
    kept — no deletion, no forced recompile. app.apk is never touched by the repair
    (world-readable; ART maps it read-only)."""
    if helper_moved(appid):
        return False, "Use ATL USB Storage to restore this app"
    if not appid.startswith(PREFIX) or "/" in appid or not os.path.isdir(os.path.join(APPS, appid)):
        return False, "unknown app"
    d = os.path.join(APPS, appid)
    app_uid = _app_uid(d)
    if app_uid is None:
        log("move-back: cannot tell %s's uid (no file the app itself created under run/) — restored "
            "files stay owned by the manager; the restored ART cache is repaired on move-back "
            "instead (recompile outputs removed, cache directories made writable — see "
            "_repair_restored_cache)" % appid)
    msgs, ok = [], True
    for label, srcp in (("app.apk", os.path.join(d, "app.apk")),
                        ("ART cache", os.path.join(d, ART_CACHE))):
        if not os.path.islink(srcp):
            msgs.append("%s: already internal" % label)
            continue
        target = os.path.realpath(srcp)
        if not os.path.exists(target) and label == "ART cache" and ok:  # the APK is here: ART makes the cache again
            os.unlink(srcp)
            msgs.append("ART cache: the USB copy is gone, made again at the next start")
            continue
        if not os.path.exists(target):
            msgs.append("%s: the USB copy is gone (is the drive connected?)" % label)
            ok = False
            continue
        good, msg = storage_files.move_back(srcp, target, log)
        msgs.append("%s: %s" % (label, msg))
        if not good:
            ok = False
            break
        # the manager copied the files back as itself; ART runs as the app, so hand the restored
        # files to the app's uid or the next recompile fails with EPERM (C's stale-cache finding (c))
        if app_uid is None:
            if label == "ART cache":
                n_zero, n_dex = _repair_restored_cache(srcp, appid)
                msgs.append("%s: restored but the app uid is unknown (no chown attempted) — "
                            "recompile outputs removed (%d .dex + %d 0-byte files); ART will "
                            "rebuild them as the app on next launch" % (label, n_dex, n_zero))
            else:
                msgs.append("%s: restored but the app uid is unknown (no chown attempted) — "
                            "see nrmgr.log" % label)
        elif not _chown_app_tree(srcp, app_uid, appid):
            if label == "ART cache":
                n_zero, n_dex = _repair_restored_cache(srcp, appid)
                msgs.append("%s: restored but could not be chowned to the app uid %d — "
                            "recompile outputs removed (%d .dex + %d 0-byte files); ART will "
                            "rebuild them as the app on next launch (see nrmgr.log)"
                            % (label, app_uid, n_dex, n_zero))
            else:
                msgs.append("%s: restored but could not be chowned to the app uid %d — see "
                            "nrmgr.log; the restored ART cache is repaired instead (recompile "
                            "outputs removed, cache directories made world-writable) and ART "
                            "rebuilds them as the app on next launch"
                            % (label, app_uid))
    if ok:
        # the app is fully back on flash: drop its (now empty) folder on the drive, if it is empty
        try:
            _on, _okk, _drv = app_usb_state(appid)
            if not _on:
                drive = atl_usb_drive()
                if drive:
                    os.rmdir(_usb_app_dir(drive, appid))
        except OSError:
            pass
        try:
            os.remove(os.path.join(d, "run", "usb-rt-identity"))
        except OSError:
            pass
        status("moved %s back to internal storage" % appid)
        return True, "moved back to internal storage (%s)" % "; ".join(msgs)
    return False, "; ".join(msgs)


def runtime_on_usb():
    """(on_usb, target) for the shared runtime: rt/ is a symlink (target is the resolved path, or None)"""
    rt = os.path.join(D, "rt")
    if os.path.islink(rt):
        return True, os.path.realpath(rt)
    return False, None


def runtime_available():
    """True if the runtime can start (rt/AppRun is executable through any symlink)"""
    p = os.path.join(D, "rt", "AppRun")
    return os.path.isfile(p) and os.access(p, os.X_OK)



def storage_move(appid, to):
    """the /api/storage/move handler: appid is a wrapper id, to is "usb" or "internal". The shared
    runtime rt/ can never move: it holds symlinks these filesystems cannot host."""
    if to not in ("usb", "internal"):
        return False, "need to=usb|internal"
    if appid == "runtime":
        return False, "the shared runtime cannot move to a USB drive (it holds symlinks)"
    return move_app_to_usb(appid) if to == "usb" else move_app_to_internal(appid)


def storage_status():
    """everything the Storage card needs: internal free, the USB drives, which drive is the ATL drive,
    the jail files (the move feature is off without them), and per-app USB state (also the
    absent-drive guard's view, and whether the USB ART cache holds 0-byte files)"""
    drives = detect_usb_drives()
    drive = atl_usb_drive()
    jail_conf, jail_reason = jail_files()
    apps = []
    for a in installed():
        on_usb, ok, drv = app_usb_state(a["id"])
        apps.append({"id": a["id"], "title": a["title"], "on_usb": on_usb, "usb_ok": ok, "usb_drive": drv,
                     "usb_cache_bad": storage_files.usb_cache_has_zero_bytes(os.path.join(APPS, a["id"]))})
    return {"internal_free_mb": free_mb(), "drives": drives,
            "atl_drive": drive["mount"] if drive else None,
            "jail": {"ok": jail_conf is not None, "reason": jail_reason or ""},
            "apps": apps}


def _log_tail(path, n):
    """the last n bytes of a file (from a line start), or None"""
    try:
        with open(path, "rb") as f:
            f.seek(0, 2)
            size = f.tell()
            f.seek(max(0, size - n))
            data = f.read()
    except OSError:
        return None
    if size > n and b"\n" in data:
        data = b"[... start left out ...]\n" + data.split(b"\n", 1)[1]
    return data


def problem_report(appid):
    """(zip, summary, file name) for one app, or for the manager and all apps (appid "all")"""
    try:
        mv = json.load(open(os.path.join(D, "appinfo.json"))).get("version", "?")
    except (OSError, ValueError):
        mv = "?"
    try:
        rtv = open(os.path.join(D, "rt", "IMAGE")).read().strip()
    except OSError:
        rtv = "?"
    fields = [("Build", "ATL WebOS Non-Rooted, manager %s" % mv), ("Runtime", rtv)] + gpu_fields()
    if appid == "all":
        apps = [(a["id"], os.path.join(APPS, a["id"])) for a in installed()]
        fields += [("App folder", "%s: %s" % (i, app_folder_facts(i))) for i, _d in apps]
        files = [("manager/%s" % n, os.path.join(RUN, n))
                 for n in ("manager.log", "nrmgr.log", "nrmgr.out", "nrui.log", "shim.log")]
        files.append(("manager/gpu.txt", gpu_check().get("_raw", "").encode()))
        # each app's last run too (the start and end of each log), so one report covers every app
        listed = installed()
        titles = [report.safe_name(a["title"]) for a in listed]  # two apps can have the same title: then its id too
        names = {a["id"]: t if titles.count(t) == 1 else "%s-%s" % (t, a["id"][len(PREFIX):]) for a, t in zip(listed, titles)}
        for a in listed:
            r = os.path.join(APPS, a["id"], "run")
            for n in ("nr.log", "app.log", "shim.log", "vdec.log"):
                data = report.read_log(os.path.join(r, n), 393216)
                if data:
                    files.append(("apps/%s/%s" % (names[a["id"]], n), data))
            files += webview_files(r, "apps/%s/" % names[a["id"]])
        lay = engine_layout() if os.path.isfile("/usr/lib/libcbe.so") else None
        if lay:
            files.append(("webview-engine-layout.txt", lay))
        return report.tv_report(apps, fields, files)
    if not appid.startswith(PREFIX) or "/" in appid or not os.path.isdir(os.path.join(APPS, appid)):
        raise LookupError("unknown app")
    d = os.path.join(APPS, appid)
    r = os.path.join(d, "run")
    logs = [("app.log", r + "/app.log"), ("shim.log", r + "/shim.log"), ("vdec.log", r + "/vdec.log"),
            ("launcher.log", r + "/nr.log")]
    # the TV web engine of the app's WebViews: the helper's own log (steps, crash report), the engine's output and,
    # once the app has used it, the engine's class layouts read from this TV's libraries (engdump.py)
    files = [("manager-activity.log", report.lines_about(LOG, appid))] + webview_files(r)
    # the manager's own last two starts: how its window ended ("ATL closed" while the app kept running)
    files += [("manager/%s.log%s" % (n, prev), os.path.join(RUN, "%s.log%s" % (n, prev)))
              for n in ("manager", "nrui", "shim") for prev in ("", ".prev")]
    fields.append(("App folder", app_folder_facts(appid)))
    return report.app_report(appid, d, logs, fields, files, settings=read_settings(appid))


def engine_layout():
    """this TV's web engine vtables (engdump.py, cached in run/), or None; never raises"""
    try:
        import engdump
        return engdump.cached(RUN)
    except Exception as e:
        return ("# engdump failed: %r\n" % e).encode()


def webview_files(rundir, prefix=""):
    """[(name in the report, bytes)] of an app's TV web engine files, when it used the engine"""
    c = os.path.join(rundir, "cbe")
    if not os.path.isdir(c):
        return []
    out = [(prefix + "webview-helper.log", _log_tail(os.path.join(c, "atlcbe.log"), 131072)),
           (prefix + "webview-engine.log", _log_tail(os.path.join(c, "cbe.log"), 131072)),
           (prefix + "webview-window-test.txt", _log_tail(os.path.join(c, "autotry.txt"), 16384))]
    if not prefix:
        out.append(("webview-engine-layout.txt", engine_layout()))
    return [(n, b) for n, b in out if b]


# the extra logging lines of the app launcher (RUN_SH) before 0.2.180, and since: the switch file keeps it on
XL_RUN_OLD = b'''if [ -f "$R/extra-logging-next" ]; then
	mv -f "$R/extra-logging-next" "$R/extra-logging"; LIM=2097152; XL=true
'''
XL_RUN_NEW = b'''if [ -f "$R/extra-logging-on" ] || [ -f "$R/extra-logging-next" ]; then
	rm -f "$R/extra-logging-next"; : > "$R/extra-logging"; LIM=2097152; XL=true
'''


def _launcher(appid):
    """path and text of the app's launcher script (bin/run.sh; bin/run when it is the script, not the video helper)"""
    for name in ("bin/run.sh", "bin/run"):
        p = os.path.join(APPS, appid, name)
        try:
            with open(p, "rb") as f:
                data = f.read(1 << 20)
        except OSError:
            continue
        if not data.startswith(b"\x7fELF"):
            return p, data
    return None, b""


def launcher_keeps_extra(appid):
    """the app's launcher knows the extra logging switch (made from 0.2.180 on, or updated by upgrade_launcher_extra)"""
    return report.EXTRA_KEEP.encode() in _launcher(appid)[1]


def upgrade_launcher_extra(appid):
    """apps installed before 0.2.180: their launcher logged more only at the start after the request. Where the
    app's files are writable (webOS installed them so on the test TV; elsewhere the page asks for Reinstall), its
    extra logging lines are replaced by those of RUN_SH and the rest of the script stays as it is. A new file
    replaces the old one, so a launcher that is running keeps reading the old one."""
    p, data = _launcher(appid)
    if not p or XL_RUN_NEW in data or XL_RUN_OLD not in data or XL_RUN_NEW.decode() not in RUN_SH:
        return False
    try:
        _publish(p, data.replace(XL_RUN_OLD, XL_RUN_NEW, 1), 0o755)
        return True
    except OSError:
        return False


# launchers made before 0.2.188 read the boot image's sizes with busybox wc -c, which reads the whole files (boot.oat
# is 19 MB): 0.39 s of every start on a 1.2 GB TV. The manager's start rewrites that expression where the app's
# files are writable (the stamp it gives is the same); elsewhere a Reinstall brings the new launcher.
STAMP_RUN_OLD = b'$(wc -c < "$B/boot.art" 2>/dev/null | tr -d \' \') $(wc -c < "$B/boot.oat" 2>/dev/null | tr -d \' \')"'
STAMP_RUN_NEW = b'$(stat -c %s "$B/boot.art" 2>/dev/null) $(stat -c %s "$B/boot.oat" 2>/dev/null)"'


# launchers made before 0.2.191 start the hardware video helper without ATLVDEC_CAPS and ATL without
# ATL_HWDEC_CAPS: ATL then advertises what it did before (AVC, HEVC, VP9 at 1080p). Rewritten like the stamp.
CAPS_RUN = [
    (b'ATLVDEC_WINID_FILE="$V.winid" \\\n', b'ATLVDEC_WINID_FILE="$V.winid" ATLVDEC_CAPS="$R/hwcaps.json" \\\n'),
    (b'HWENV="ATL_HWDEC=1 ATL_HWDEC_SOCK=$V"\n', b'HWENV="ATL_HWDEC=1 ATL_HWDEC_SOCK=$V ATL_HWDEC_CAPS=$R/hwcaps.json"\n'),
]


# launchers made before 0.2.222 do not read the manager's General settings (run/general.conf): the line that collects
# the app's ENV_ settings reads that file first. The current launcher reads the DRM plugin activation before both.
GENERAL_RUN = (b"""EXTRA=$( (sed -n 's/^ENV_//p' "$D/apk.conf"; """,
               b"""EXTRA=$( (sed -n 's/^ENV_//p' "$M/run/drm/active.conf" 2>/dev/null; sed -n 's/^ENV_//p' "$M/run/general.conf" 2>/dev/null; sed -n 's/^ENV_//p' "$D/apk.conf"; """)
GENERAL_RUN_PREV = b"""EXTRA=$( (sed -n 's/^ENV_//p' "$M/run/general.conf" 2>/dev/null; sed -n 's/^ENV_//p' "$D/apk.conf"; """
DRM_STORAGE_RUN = b"""# per-app private storage for DRM provider persistent data (licences/certificates); no /tmp paths
mkdir -p "$P/data/drm" 2>/dev/null
chmod 700 "$P/data/drm" 2>/dev/null
DRMENV="ATL_DRM_STORAGE_DIR=$P/data/drm"
"""
DRM_GMP_RUN = b"""# webOS 4's Widevine CDM (libwvcdm_shared) needs libgmp.so.3, which asks for an executable
# stack. When the app starts without the GPU path (ATL_GL=sw, run/gpu-off), the loader has
# not made the stack executable early and dlopen(libwvcdm) fails (EINVAL). Preload it with
# the app whenever a DRM provider is configured.
case " $EXTRA " in
*" ATL_DRM_PROVIDER="*)
	[ -f /usr/lib/libgmp.so.3 ] && PRELOAD="${PRELOAD:+$PRELOAD:}/usr/lib/libgmp.so.3" ;;
esac
"""
DRM_ENV_RUN = ((b'GIO_EXTRA_MODULES= $HWENV $SKIAENV $CBEENV $SPENV $LIBENV $EXTRA \\\n',
                b'GIO_EXTRA_MODULES= $HWENV $SKIAENV $CBEENV $SPENV $LIBENV $DRMENV $EXTRA \\\n'),)


INPUT_RUN = (
    (b'ATL_KEY_TRACE=4000 ', b'ATL_KEY_TRACE=4000 ATL_DPAD_DEBUG=1 ATL_SKIA_ROOT_STATS=1 '),
    (b'ATL_IS_TELEVISION=1 ATL_DENSITY=320 ', b'ATL_INPUT_FIFO="$R/ti.in" ATL_IS_TELEVISION=1 ATL_DENSITY=320 '),
    (b'DP=$(cv DPAD); [ "$DP" = mouse ]', b'DP=$(cv DPAD); [ -n "$DP" ] || DP=keys; [ "$DP" = mouse ]'),
)
SOCKET_RUN = ((b'''S=/tmp/xdg/wayland-$(echo "$ID" | tr . -)
''', b'''S=/tmp/xdg/wayland-$(echo "$ID" | tr . -)
rm -f "$S"  # the last run's: it stays, and the wait below would take it for the new bridge's (app without a display)
'''),)
# when an app draws on the CPU instead of the GPU: the choice at the start, the minute after which a failure is
# forgotten, and the rule at the end (the rest of the script). They only work together, so all are replaced or none
GPU_PARTS = (rb'(?s)(?<=\nGPUENV=ATL_GPU_WL=1\n).*?(?=# ATL accepts multiple APKs)',
             rb'(?m)^\( while sleep 60; do .*$',
             rb'(?s)(?<=\n)# a crash or failure within a minute on the GPU.*')


# launchers made before 0.2.255 do not look for what waits in run/apps/<app>/: RUN_SH's lines for it go before the same
# line of theirs
UP_RUN = b"up() { cut -d' ' -f1 /proc/uptime; }\n"
WAIT_DIR = b"W=$M/run/apps/$ID\n"
WAIT_RUN = RUN_SH.encode()[RUN_SH.encode().index(b"# Some TVs do not let the manager write"):RUN_SH.encode().index(UP_RUN)]


def launcher_takes_over(appid):
    return WAIT_DIR in _launcher(appid)[1]


def _gpu_rule(script):
    """an app's launcher with the GPU rule of RUN_SH"""
    now = [re.findall(part, RUN_SH.encode()) for part in GPU_PARTS]
    if any(len(n) != 1 or len(re.findall(part, script)) != 1 for part, n in zip(GPU_PARTS, now)):
        return script
    for part, (text,) in zip(GPU_PARTS, now):
        script = re.sub(part, lambda _m: text, script)
    return script


def gpu_again(appid):
    """forget that an app failed on the GPU; True if it was off"""
    off = False
    for name in ("gpu-failed", "gpu-off"):
        try:
            os.remove(os.path.join(APPS, appid, "run", name))
            off = name == "gpu-off"
        except FileNotFoundError:
            pass
        except OSError as e:
            if not _refused(e):
                raise
            _wait(appid, "gpu-again", "", e)
            off = name == "gpu-off"
    return off


def upgrade_launcher_stamp(appid):
    """replace the old size check (STAMP_RUN_OLD) and add the decoder capability file (CAPS_RUN) in the app's
    launcher; True if it was rewritten"""
    p, data = _launcher(appid)
    if not p:
        return False
    new = data
    if STAMP_RUN_OLD in new and STAMP_RUN_NEW.decode() in RUN_SH:
        new = new.replace(STAMP_RUN_OLD, STAMP_RUN_NEW, 1)
    if all(o in new for o, _n in CAPS_RUN) and all(n.decode() in RUN_SH for _o, n in CAPS_RUN):
        for o, n in CAPS_RUN:
            new = new.replace(o, n, 1)
    if GENERAL_RUN[0] in new:
        new = new.replace(GENERAL_RUN[0], GENERAL_RUN[1], 1)
    elif GENERAL_RUN_PREV in new:
        new = new.replace(GENERAL_RUN_PREV, GENERAL_RUN[1], 1)
    if GENERAL_RUN[1] in new:
        new = new.replace(b") | tr '\\n' ' ')\n", b") | tr '\\n' ' ' )\n", 1)
    if DRM_STORAGE_RUN not in new and GENERAL_RUN[1] in new:
        at = new.find(GENERAL_RUN[1])
        end = new.find(b'\n', at)
        if end >= 0:
            new = new[:end + 1] + DRM_STORAGE_RUN + new[end + 1:]
    if DRM_GMP_RUN not in new:
        at = new.find(b"# sound goes to the TV's PulseAudio;")
        if at >= 0:
            new = new[:at] + DRM_GMP_RUN + new[at:]
    for old, changed in DRM_ENV_RUN:
        if old in new and changed not in new:
            new = new.replace(old, changed, 1)
    for old, changed in INPUT_RUN + SOCKET_RUN:
        if old in new and changed not in new and changed.decode() in RUN_SH:
            new = new.replace(old, changed, 1)
    if WAIT_DIR not in new and new.count(UP_RUN) == 1:
        new = new.replace(UP_RUN, WAIT_RUN + UP_RUN)
    new = _gpu_rule(new)
    # Upgrade both the legacy launcher and the first private launcher,
    # which refused to start after the developer-mode boot permission reset.
    legacy = (b'fixperm() { for t in home data;' in new and
              b'HOME="$R/home" ANDROID_APP_DATA_DIR="$R/data"' in new)
    first_private = b'private_state() (' in new and b' = "$(id -u):700" ] || exit 1' in new
    if ((legacy or first_private) and b'@MANAGER@' not in new and
            b'M=$(dirname "$D")/' + MANAGER_ID.encode() + b'\n' in new):
        new = RUN_SH.replace("@MANAGER@", MANAGER_ID).encode()
    if new == data:
        return False
    try:
        _publish(p, new, 0o755)
        return True
    except OSError:
        return False


def upgrade_app_helpers(appid):
    """an app's bin/run (the hardware video helper, atlvdec) and bin/libatlcbe.so are copies the manager put in when it
    made the app, so a manager update never reached them: apps made earlier ran the helper of 10 Dec, which
    ignored Mode B's audio (2026-12-11), while their settings asked for it. Replaced here with the manager's copies
    where they differ and the app's files are writable (a new file: a helper that is running keeps the old one); an
    app whose bin/run is the script (made by a manager without the helper) is left as it is. Names of the files
    replaced."""
    done = []
    b = os.path.join(APPS, appid, "bin")
    for src, name, mode in ((os.path.join(D, "bin", "atlvdec"), "run", 0o755),
                            (os.path.join(D, "bin", "libatlcbe.so"), "libatlcbe.so", 0o644)):
        dst = os.path.join(b, name)
        try:
            with open(src, "rb") as f:
                new = f.read()
            with open(dst, "rb") as f:
                old = f.read()
        except OSError:
            continue  # the manager or the app has no such file
        if old == new or (name == "run" and not old.startswith(b"\x7fELF")):
            continue
        try:
            _publish(dst, new, mode)
            done.append(name)
        except OSError as e:
            # an app made by 0.2.203's manager or older: its bin/ is root's 0755. Said, not skipped in silence
            log("helper of %s not updated (%s): Rebuild the app on the manager page" % (appid, e.strerror or e))
            try:
                title = json.load(open(os.path.join(APPS, appid, "appinfo.json"))).get("title", appid)
            except (OSError, ValueError):
                title = appid
            status("%s has an old video helper: press Rebuild on it in the manager page" % title)
    return done


def extra_requested(appid):
    for name, on in (("extra-logging-on", True), ("extra-logging-off", False)):
        if os.path.exists(_waiting(appid, name)):
            return on
    return report.extra_requested(os.path.join(APPS, appid, "run"))


def extra_logging(appid, on=True):
    if not appid.startswith(PREFIX) or "/" in appid or not os.path.isdir(os.path.join(APPS, appid, "run")):
        return False, "unknown app"
    names = ("extra-logging-on", "extra-logging-off")
    try:
        try:
            report.request_extra(os.path.join(APPS, appid, "run"), on)
            _waited(appid, *names)
        except OSError as e:
            if not _refused(e):
                raise
            _waited(appid, names[on])
            _wait(appid, names[not on], "", e)
    except OSError as e:
        return False, "cannot save (%s)" % e
    if not on:
        return True, _saved(appid, "extra logging is off from the next start of the app")
    if not helper_moved(appid) and not launcher_keeps_extra(appid):
        upgrade_launcher_extra(appid)
    if os.path.exists(_waiting(appid, names[0])) and not launcher_takes_over(appid):
        return True, _saved(appid, "")
    if not launcher_keeps_extra(appid):
        return True, ("extra logging is on for the next start only: this app was installed by an older ATL WebOS, "
                      "tap Reinstall once so it stays on. Open the app on the TV, make the problem happen, then tap Get report")
    return True, ("extra logging is on for every start of the app until you turn it off: open the app on the TV, make "
                  "the problem happen, then tap Get report")


def app_id_for(pkg):
    """Preserve existing wrapper IDs even after another colliding app is removed."""
    slug = re.sub(r"[^a-z0-9]", "", (pkg or "app").lower())[-40:] or "app"
    primary = PREFIX + slug
    suffix = hashlib.sha256(pkg.encode()).hexdigest()[:16]
    alternate = PREFIX + slug[:24] + suffix
    available = None
    for name in (primary, alternate):
        folder = os.path.join(APPS, name)
        if not os.path.lexists(folder) or not app_there(name):
            available = available or name
            continue
        try:
            with open(os.path.join(folder, "apk.conf")) as conf:
                if next((line[4:].strip() for line in conf if line.startswith("PKG=")), None) == pkg:
                    return name
        except (OSError, UnicodeError):
            continue  # Unreadable wrappers are occupied.
    if available is None:
        raise ValueError("Cannot safely identify the existing app")
    return available


def build_ipk(appid, title, apk_path, icon_png, pkg, leanback, out_path, splash_png=None, gl=None, resources=None):
    jail = jail_files()
    if not jail[0]:
        log("build_ipk: no verified jail files (%s) — built without them, USB move stays off" % jail[1])
    return wrapper_ipk.write_ipk(
        appid, title, apk_path, icon_png, pkg, leanback, out_path, splash_png, gl, resources,
        manager=D, launcher=RUN_SH.replace("@MANAGER@", MANAGER_ID).encode(),
        previous_version=app_version(appid), jail=jail)


# The TV's GL driver as rt/AppRun checks it before each app (bin/atlglprobe): its key=value result, run once per
# manager start. "result=ok" means a GLES context worked; AppRun starts apps without the driver when it is missing,
# does not load or crashes.
_gpu_lock = threading.Lock()
_gpu = None


def gpu_check(fresh=False):
    """fresh: run the driver check again now (the TV screen's "Check again"), not AppRun's result cached since boot"""
    global _gpu
    with _gpu_lock:
        if fresh:
            try:  # AppRun's cache of the probe, per user: the manager's own, apps keep theirs
                os.unlink("/tmp/atlnr-lg-gl-%d/probe.txt" % os.getuid())
            except OSError:
                pass
            _gpu = None
        if _gpu is None:
            res = {}
            try:
                # ATL_GL_PROBE_PIXEL: the probe also draws red and reads it back (pixel=, the status light's test)
                env = dict(os.environ, ATL_GL_PROBE_ONLY="1", ATL_GL_PROBE_PIXEL="1")
                for k in ("ATL_GL", "ATL_GL_PROBE", "WAYLAND_DISPLAY"):
                    env.pop(k, None)
                # as apps get it: a driver without a surfaceless display (Mali) opens its default display, LG's
                # compositor at $XDG_RUNTIME_DIR/wayland-0; without the variable it found none ("no-display")
                env["XDG_RUNTIME_DIR"] = "/tmp/xdg"
                env["ATL_GPU_WL"] = "1"  # the decision an app (a current launcher) gets
                # No window check here: on Mali TVs (no display without a window) the check opens a test window,
                # and when it closed while the manager's own window was up, webOS closed the manager at once (issue
                # report 15 Dec 2026, webOS 10.3.2, Mali-G57). Apps run that check at their own start, before their
                # window; the status light takes its result from their logs (tv_status).
                env["ATL_GL_PROBE_WINDOW"] = "0"
                out = subprocess.run(["sh", os.path.join(D, "rt", "AppRun")], env=env, stdout=subprocess.PIPE,
                                     stderr=subprocess.DEVNULL, timeout=30).stdout.decode("utf-8", "replace")
                for line in out.splitlines():
                    k, sep, v = line.partition("=")
                    if sep and k.strip() and not k.startswith("stderr"):
                        res[k.strip()] = v.strip()
                res["_raw"] = out
            except Exception as e:
                res = {"result": "error", "error": repr(e)}
            _gpu = res
            log("gpu check", json.dumps({k: v for k, v in res.items() if not k.startswith("_")})[:600])
        return _gpu


# ---- the TV screen's status lights: what works on this TV, from real tests only ----
# Each light is green only when a test or an app's own run on this TV showed it working: the GPU light after the
# probe drew a red pixel and read it back, the others from what apps logged while they ran (Skia's GPU start, a
# video frame the TV's decoder showed, sound the app played, the pipeline the sound went into). Never from what the
# TV claims to support. Grey: nothing has tried it yet. The lines go to run/tvstatus.txt for nrui:
#   <ok|warn|bad|none>\t<label>\t<detail>   (six lights)   and   line\t<summary>
TVSTATUS = os.path.join(RUN, "tvstatus.txt")
RECHECK = os.path.join(RUN, "recheck")  # nrui's "Check again" makes it; removed when the check is done


def tv_status():
    return tv_lights.read(APPS, PREFIX, gpu_check())


def tv_status_loop():
    """run/tvstatus.txt, every 10 s from the logs (cached), the GPU test once per start and on Check again"""
    first = True
    while True:
        try:
            again = os.path.exists(RECHECK)
            if first or again:
                gpu_check(fresh=True)
            lights, line = tv_status()
            body = "".join("%s\t%s\t%s\n" % x for x in lights) + "line\t%s\n" % line
            tmp = TVSTATUS + ".tmp"
            with open(tmp, "w") as f:
                f.write(body)
            os.replace(tmp, TVSTATUS)
            if first or again:
                log("tv status", json.dumps([x[:2] for x in lights]), line)
            if again:
                os.unlink(RECHECK)
        except Exception as e:
            log("tv status failed:", repr(e))
            try:
                os.unlink(RECHECK)
            except OSError:
                pass
        first = False
        for _ in range(10):
            time.sleep(1)
            if os.path.exists(RECHECK):
                break


def soc_name():
    """the TV's chip as the kernel names it (/proc/cpuinfo Hardware, or the device tree model), or "" """
    try:
        for line in open("/proc/cpuinfo"):
            if line.lower().startswith("hardware") and ":" in line:
                return line.split(":", 1)[1].strip()
    except OSError:
        pass
    for p in ("/proc/device-tree/model", "/sys/firmware/devicetree/base/model"):
        try:
            return open(p, "rb").read().decode("utf-8", "replace").strip("\x00 \n")
        except OSError:
            pass
    return ""


def gpu_fields():
    """report lines about the TV's chip and GPU driver (what the GL check found), for GPU-specific problems"""
    g = gpu_check()
    gpu = ", ".join(x for x in (g.get("gl_renderer"), g.get("gl_version")) if x) or "not identified"
    egl = "EGL %s %s, %s display, surfaceless/image/dmabuf %s/%s/%s" % (
        g.get("egl_vendor", "?"), g.get("egl_version", "?"), g.get("platform", "?"), g.get("ext_surfaceless", "?"),
        g.get("ext_image", "?"), g.get("ext_dmabuf", "?"))
    out = [("Chip", soc_name() or "?"), ("GPU", "%s (check: %s)" % (gpu, g.get("result", "?"))), ("GPU EGL", egl)]
    if "wl_result" in g:  # the window check (drivers without a surfaceless display, e.g. Mali)
        out.append(("GPU window", "%s: %s, %s, EGL %s %s via %s display" % (
            g.get("wl_result"), g.get("wl_gl_renderer", "?"), g.get("wl_gl_version", "?"), g.get("wl_egl_vendor", "?"),
            g.get("wl_egl_version", "?"), g.get("wl_display", "?"))))
    out.append(("GPU decision", g.get("decision", "?")))
    return out


def gpu_problem():
    """why the TV's GL driver cannot run GL-only apps (a short text), or None when it passed the check"""
    g = gpu_check()
    r = g.get("result", "")
    if r in ("ok", "skipped"):
        return None
    return {"no-driver": "no GL driver found in /usr/lib",
            "no-display": "the driver has no display", "no-config": "the driver has no usable config",
            "no-context": "the driver could not create a GLES context",
            "no-current": "the driver could not use a GLES context",
            "timeout": "the driver hung"}.get(r, "the driver failed to load (exit %s)" % g.get("rc", "?"))


# apps whose 32-bit libraries draw only with OpenGL: their apk.conf gets ENV_ATL_GL=lg (LG's GPU driver)
GL_LIBS = {"libflutter.so": "Flutter", "libunity.so": "Unity", "libgodot_android.so": "Godot", "libgdx.so": "libGDX"}


def needs_gl(apk_path):
    """the engine name if the APK's 32-bit libraries draw only with OpenGL (none of them run without a GL driver)"""
    try:
        import zipfile
        with zipfile.ZipFile(apk_path) as z:
            for n in z.namelist():
                if n.startswith("lib/armeabi") and os.path.basename(n) in GL_LIBS:
                    return GL_LIBS[os.path.basename(n)]
    except (OSError, ValueError, zipfile.BadZipFile):
        pass
    return None


COMPANION = "/tmp/usb/atl-store"
COMPANION_ID = "io.github.sarahahzub.atlstorage"


def helper_moved(appid):
    # Only the optional companion owns these links, even if the drive is absent.
    apk = os.path.join(APPS, appid, "app.apk")
    try:
        return os.readlink(apk) == COMPANION + "/apps/" + appid + "/payload/app.apk"
    except OSError:
        return False


def queue_usb_apk(appid, apk_path, resources):
    # Never replace a moved wrapper through webOS. Publish only a complete APK.
    inbox = COMPANION + "/updates"
    if resources or os.path.lexists(os.path.join(APPS, appid, "density.apk")):
        return False, "Restore this split app internally before updating it"
    try:
        live = os.path.join(APPS, appid, "app.apk")
        if not os.path.isfile(live) or not os.path.isdir(inbox):
            return False, "Connect USB and enable updates in ATL USB Storage first"
        if bundleapk.is_compact(live):  # the helper would refuse it at every sync, before the other apps' updates
            return False, "Restore this app to internal storage in ATL USB Storage before updating it"
        with tempfile.NamedTemporaryFile(dir=inbox, delete=False) as tmp:
            try:
                with open(apk_path, "rb") as source:
                    shutil.copyfileobj(source, tmp, 256 * 1024)
                tmp.flush()
                os.fchmod(tmp.fileno(), 0o644)
                os.fsync(tmp.fileno())
                os.replace(tmp.name, os.path.join(inbox, appid))
            finally:
                if os.path.exists(tmp.name):
                    os.unlink(tmp.name)
    except OSError as e:
        return False, "USB staging failed: " + str(e)
    return True, "Queued on USB. Close ATL and open ATL USB Storage to verify and apply."


def _size(path):
    try:
        return os.path.getsize(path)
    except OSError:
        return -1


def _unlink_usb_cache(appid):
    """an install over an app on USB: its ART cache there belongs to the old APK, and the install puts app.apk back on
    internal storage. The link goes (also a dangling one: the drive can be gone for good), so the cache is made again
    internally. Returns the app's folder on the drive, to remove once the new APK is installed, or None."""
    on_usb, _ok, drive = app_usb_state(appid)
    if not on_usb:
        return None
    cache = os.path.join(APPS, appid, ART_CACHE)
    try:
        if os.path.islink(cache):
            os.unlink(cache)
    except OSError as e:
        log("install over USB: cannot drop the old ART cache link:", repr(e))
    return _usb_app_dir({"mount": drive}, appid) if drive else None


def _compact(apk_path, title, resource_size=0):
    """An APK of our own (an upload, a download, a merged bundle) stores its code once on the TV, if there is room for the
    larger file. ATL USB Storage updates an app it moved only if both APKs have an intact signature, so where it is in
    use the APK stays as it came."""
    if os.path.isdir(COMPANION) or os.path.isdir(os.path.join(APPS, COMPANION_ID)):
        return
    try:
        status("preparing %s" % title)
        free, before, nlib = free_mb(), os.path.getsize(apk_path), _apk_parts(apk_path)[1]

        def fits(size, dex):
            if free is None:
                return True
            need = _need_mb(size, resource_size, nlib, dex // 20, dex)
            return size >> 20 < free - 20 and need << 20 <= (free << 20) + before - size
        if bundleapk.compact_apk(apk_path, fits):
            log("install: %s stored once: APK %d -> %d bytes" % (title, before, os.path.getsize(apk_path)))
    except Exception as e:  # installed as it came
        log("install: APK kept as it came:", repr(e))


def install_apk(apk_path, src, resources=None, compact=False):
    """APK file -> webOS app; returns (ok, message). compact: the file may be rewritten"""
    if not runtime_available():
        _on, target = runtime_on_usb()
        return False, ("the shared runtime is on the USB drive %s, which is not connected — reconnect it to install apps"
                       % (target or "?")) if _on else "the shared runtime is missing (rt/AppRun is not executable)"
    status("reading %s" % src)
    try:
        info = apkinfo.info(apk_path)
    except Exception as e:
        return False, "not an APK (%s)" % e
    pkg = info.get("package")
    if not pkg:
        return False, "not an APK (no package name)"
    title = (info.get("label") or pkg).strip()[:40].replace('"', "'").replace("\\", " ")  # run.sh reads it with sed
    icon = info.get("icon_png")
    if not icon:
        icon = open(os.path.join(D, "bin", "default-icon.png"), "rb").read()
    splash = None
    try:
        import atlicon
        ic, splash = atlicon.wrapper_art(icon, True, True, log, title=title)
        if ic:
            icon = ic
    except Exception as e:
        log("badge/splash failed", repr(e))
    appid = app_id_for(pkg)
    # another try for the GPU: run/gpu-off (set when the app ended within a minute on the GPU) stays after an
    # install over the app, and only removing the app (and its data) cleared it (issue #17)
    try:
        if gpu_again(appid):
            log("install %s: GPU on again (run/gpu-off removed)" % appid)
    except OSError:
        pass
    left = os.path.isdir(os.path.join(APPS, appid)) and not app_there(appid)
    if left or not os.path.isdir(os.path.join(APPS, appid)):
        _waited(appid)  # of an earlier install that was removed on the TV's home screen
    if helper_moved(appid):
        return queue_usb_apk(appid, apk_path, resources)
    if compact:
        _compact(apk_path, title, len(resources) if resources else 0)
    full = room_for(apk_path, len(resources) if resources else 0)
    if full:
        status("%s: %s" % (title, full))
        return False, full
    old_usb = _unlink_usb_cache(appid)
    apk_size = os.path.getsize(apk_path)  # now: a rebuild installs over this very file
    ipk = os.path.join(WORK, appid + ".ipk")
    try:  # the IPK goes in any case (also a partial one after an error, e.g. the flash got full)
        status("building %s (%s)" % (title, appid))
        gl = needs_gl(apk_path)
        ver = build_ipk(appid, title, apk_path, icon, pkg, info.get("leanback"), ipk, splash, gl, resources)
        os.chmod(ipk, 0o644)
        os.chmod(WORK, 0o755)
        status("installing %s" % title)
        fin = lambda t: re.search(r'"state"\s*:\s*"(installed|install failed|failed|.*fail.*)"', t) or '"errorText"' in t
        out = lunapub_until("luna://com.webos.appInstallService/dev/install",
                            {"id": appid, "ipkUrl": ipk, "subscribe": True}, fin, timeout=600,
                            poll=lambda: app_version(appid) == ver and _size(os.path.join(APPS, appid, "app.apk")) == apk_size)
    finally:
        try:
            os.remove(ipk)
        except OSError:
            pass
    log("dev/install", appid, out.replace("\n", " ")[-600:])
    failed = re.search(r'"state"\s*:\s*"[^"]*fail[^"]*"|"errorText"\s*:\s*"[^"]+|"returnValue"\s*:\s*false', out, re.I)
    ok = not failed and (app_version(appid) == ver or re.search(r'"state"\s*:\s*"installed"', out))
    if ok:
        if left:
            _run_afresh(appid)
        if old_usb and not os.path.islink(os.path.join(APPS, appid, "app.apk")):
            storage_files.remove_tree(old_usb)
        status("preparing %s (native libraries, compiled code)" % title)
        prepare_app(appid)
        cleanup_helper_sync()
        status("installed %s: open it from the home screen" % title)
        if gl:
            bad = gpu_problem()
            if bad:
                log("install", appid, "is a", gl, "app; GPU check:", bad)
                return True, ("installed %s (%s), but it is a %s app: it draws only with OpenGL, and this TV's GPU "
                              "driver did not pass the check (%s), so it will probably not start" % (title, appid, gl, bad))
            return True, "installed %s (%s; a %s app: it draws on the TV's GPU)" % (title, appid, gl)
        return True, "installed %s (%s)" % (title, appid)
    m = re.search(r'"errorText"\s*:\s*"([^"]*)"', out)
    status("install of %s failed: %s" % (title, m.group(1) if m else "see log"))
    return False, "install failed: %s" % (m.group(1) if m else out[-300:])


# ------------------------------------------------------------------ uninstall cleanup
# Uninstalling the manager removes its Android apps too. webOS runs nothing of a developer app at its uninstall, so:
# the manager's own service (io.github.sarahahzub.webosatl.service) keeps a marker in a private DB8 kind, which
# webOS deletes with the manager (not on updates), and a separate helper app (bin/clean.ipk) has a persistent
# Activity Manager watch on it. The kind's deletion starts the helper, which removes the apps listed here and then
# itself (manager/clean/service.js). The helper is (re)installed when missing or older, and gets the current app
# list after every install and removal.
CLEAN_ID = "io.github.sarahahzub.webosatl.clean"
_clean_lock = threading.Lock()


def cleanup_helper_sync():
    threading.Thread(target=_cleanup_helper_sync, daemon=True).start()


def _arm_ok(reply):
    # luna-send-pub can print diagnostics alongside the single JSON reply.
    # Nested operations (e.g. putKind) can succeed even when the watch fails.
    for line in reply.splitlines():
        try:
            result = json.loads(line)
        except ValueError:
            continue
        if isinstance(result, dict) and "returnValue" in result:
            return result["returnValue"] is True
    return False


def _cleanup_helper_sync():
    with _clean_lock:
        try:
            ipk = os.path.join(D, "bin", "clean.ipk")
            try:
                want = open(os.path.join(D, "bin", "clean.version")).read().strip()
            except OSError:
                want = None
            # the marker first: without it the helper must not be armed (it would read a missing marker as an
            # uninstalled manager)
            for delay in (0, 2, 5):
                if delay:
                    time.sleep(delay)
                r1 = lunapub("luna://%s.service/arm" % MANAGER_ID, {}, wait_ms=30000, timeout=40)
                if _arm_ok(r1):
                    break
            else:
                log("cleanup helper: the manager's marker service did not answer (%s): uninstall cleanup is off" % r1.strip()[-200:])
                return
            if want and os.path.isfile(ipk) and app_version(CLEAN_ID) != want:
                fin = lambda t: re.search(r'"state"\s*:\s*"(installed|install failed|failed|.*fail.*)"', t) or '"errorText"' in t
                out = lunapub_until("luna://com.webos.appInstallService/dev/install",
                                    {"id": CLEAN_ID, "ipkUrl": ipk, "subscribe": True}, fin, timeout=180,
                                    poll=lambda: app_version(CLEAN_ID) == want)
                log("cleanup helper install:", app_version(CLEAN_ID), out.replace("\n", " ")[-300:])
            if app_version(CLEAN_ID) is None:
                log("cleanup helper: not installed, uninstall cleanup is off")
                return
            apps = sorted(a["id"] for a in installed())
            # USB data to clean up too: a drive was set up for ATL (its apps' files are on it, or may be)
            usb = bool(_usb_conf_id())
            # the helper keeps the list it last saved: a failed save is tried again (here, then at the next start)
            for attempt in range(5):
                r2 = lunapub("luna://%s.service/arm" % CLEAN_ID, {"apps": apps, "usb": usb}, wait_ms=30000, timeout=40)
                if _arm_ok(r2):
                    log("cleanup helper armed, %d apps: marker %s | helper %s" % (len(apps), r1.strip()[-200:], r2.strip()[-300:]))
                    return
                log("cleanup helper: saving the app list failed (try %d): %s" % (attempt + 1, r2.strip()[-200:]))
                if attempt < 4:
                    time.sleep(30)
                    apps = sorted(a["id"] for a in installed())
                    usb = bool(_usb_conf_id())
            log("cleanup helper: unable to confirm the current uninstall watch")
        except Exception as e:
            log("cleanup helper:", repr(e))


def remove_app(appid, allow_legacy=False):
    if "/" in appid or not (appid.startswith(PREFIX) or (allow_legacy and (appid in LEGACY_MANAGER_IDS or appid.startswith(LEGACY_PREFIXES)))):
        return False, "not a ATL WebOS app"
    if helper_moved(appid):
        return False, "Restore the app in ATL USB Storage before uninstalling"
    _on_usb, _usb_ok, _usb_drive = app_usb_state(appid)
    status("removing %s" % appid)
    lunapub("luna://com.webos.applicationManager/dev/closeByAppId", {"id": appid}, timeout=20)
    fin = lambda t: re.search(r'"state"\s*:\s*"(removed|.*fail.*)"', t) or '"errorText"' in t
    out = lunapub_until("luna://com.webos.appInstallService/dev/remove", {"id": appid, "subscribe": True}, fin,
                        timeout=180, poll=lambda: not app_there(appid))
    log("dev/remove", appid, out.replace("\n", " ")[-400:])
    for _ in range(20):
        if not app_there(appid):
            shutil.rmtree(os.path.join(APPS, appid), ignore_errors=True)  # what webOS 3 leaves, as far as it may
            _waited(appid)
            _rm, left = _remove_usb_trees(appid)
            cleanup_helper_sync()
            status("removed %s" % appid)
            if left:
                return True, "removed, but its USB copy could not be deleted — it is listed under leftovers"
            if _on_usb and not _usb_ok:
                return True, "removed (its data stays on the disconnected USB drive — reconnect the drive and it will show up under leftovers)"
            return True, "removed"
        time.sleep(1)
    return False, "remove failed: " + out[-300:]


def _usb_tree_paths(appid):
    """USB trees belonging to one app: <drive>/webosatl/<appid> on every detected drive"""
    out = []
    try:
        drives = detect_usb_drives()
    except Exception:
        return out
    for d in drives:
        p = os.path.join(d["mount"], USB_DIR, appid)
        if os.path.lexists(p):
            out.append(p)
    return out


def _remove_usb_trees(appid):
    """delete an app's USB trees (they survive dev/remove of the wrapper dir); returns (removed, left)"""
    removed, left = [], []
    for p in _usb_tree_paths(appid):
        try:
            storage_files.remove_tree(p)
            if os.path.lexists(p):
                left.append(p)
            else:
                removed.append(p)
        except OSError as e:
            log("USB tree not removed:", p, e)
            left.append(p)
    return removed, left


def remove_all_apps():
    """remove every installed app (the manager itself stays): one call for the page's Remove-all button"""
    apps = [a["id"] for a in installed()]
    if not apps:
        return True, "no apps installed"
    done, failed = [], []
    for appid in apps:
        ok, _msg = remove_app(appid)
        (done if ok else failed).append(appid)
    _legacy_cache["t"] = 0
    status("removed all apps: %d ok, %d failed" % (len(done), len(failed)))
    if failed:
        return False, "removed %d apps; failed: %s" % (len(done), ", ".join(failed))
    return True, "removed %d apps" % len(done)


_legacy_cache = {"t": 0, "items": []}


def legacy_items():
    """leftovers of the pre-rename manager: old-ID apps/manager, orphaned USB trees, the USB runtime tree.
    Listed only — nothing is removed until the user taps Remove in the page. Cached 60 s (sizes walk trees)."""
    if time.time() - _legacy_cache["t"] < 60:
        return _legacy_cache["items"]
    out = []
    try:
        names = sorted(os.listdir(APPS))
    except OSError:
        names = []
    for d in names:
        if d in LEGACY_MANAGER_IDS or d.startswith(LEGACY_PREFIXES):
            title = d
            try:
                title = json.load(open(os.path.join(APPS, d, "appinfo.json"))).get("title", d)
            except (OSError, ValueError):
                pass
            try:
                mb = round(storage_files.tree_stats(os.path.join(APPS, d))[1] / 1048576.0, 1)
            except OSError:
                mb = 0
            out.append({"id": d, "title": title, "mb": mb, "drive": "",
                        "kind": "manager" if d in LEGACY_MANAGER_IDS else "app"})
    try:
        drives = detect_usb_drives()
    except Exception:
        drives = []
    try:
        rt_on_usb = runtime_on_usb()[0]
    except Exception:
        rt_on_usb = False
    for drv in drives:
        base = os.path.join(drv["mount"], USB_DIR)
        try:
            entries = sorted(os.listdir(base))
        except OSError:
            continue
        for e in entries:
            p = os.path.join(base, e)
            if e == "rt":
                if not rt_on_usb and os.path.isdir(p):
                    try:
                        mb = round(storage_files.tree_stats(p)[1] / 1048576.0, 1)
                    except OSError:
                        mb = 0
                    out.append({"id": "rt", "title": "Shared runtime on USB (%s)" % drv["mount"],
                                "mb": mb, "drive": drv["mount"], "kind": "usb-runtime"})
                continue
            if e.startswith(PREFIX) or e.startswith(LEGACY_PREFIXES):
                if os.path.isdir(os.path.join(APPS, e)):
                    continue  # live app: its wrapper dir exists, the USB tree belongs to it
                if not os.path.lexists(p):
                    continue
                try:
                    mb = round(storage_files.tree_stats(p)[1] / 1048576.0, 1)
                except OSError:
                    mb = 0
                out.append({"id": e, "title": e, "mb": mb, "drive": drv["mount"], "kind": "usb"})
    _legacy_cache["t"] = time.time()
    _legacy_cache["items"] = out
    return out


def remove_legacy(appid, drive, kind):
    """remove one leftover listed by legacy_items(): an old-ID app/manager, an orphaned USB tree, or the USB
    runtime tree. Only ever runs when the user taps Remove — never automatic, never a silent wipe."""
    if kind in ("app", "manager"):
        if not (appid in LEGACY_MANAGER_IDS or appid.startswith(LEGACY_PREFIXES)):
            return False, "not a leftover"
        ok, msg = remove_app(appid, allow_legacy=True)
        if ok:
            _legacy_cache["t"] = 0
        return ok, msg
    if kind in ("usb", "usb-runtime"):
        if not appid or "/" in appid or not drive:
            return False, "bad leftover"
        if kind == "usb" and not (appid.startswith(PREFIX) or appid.startswith(LEGACY_PREFIXES)):
            return False, "not a leftover"
        try:
            mounts = [d["mount"] for d in detect_usb_drives()]
        except Exception:
            return False, "no USB drive found"
        if drive not in mounts:
            return False, "that USB drive is not connected"
        if kind == "usb-runtime":
            try:
                _on_usb = runtime_on_usb()[0]
            except Exception:
                _on_usb = False
            if _on_usb:
                return False, "the runtime is on that USB drive — it is in use"
        p = os.path.join(drive, USB_DIR, "rt" if kind == "usb-runtime" else appid)
        if not os.path.lexists(p):
            return False, "already gone"
        try:
            storage_files.remove_tree(p)
        except OSError as e:
            return False, "could not remove (%s)" % e
        if os.path.lexists(p):
            return False, "could not remove (in use or not writable)"
        _legacy_cache["t"] = 0
        status("removed leftover %s" % p)
        return True, "removed"
    return False, "unknown leftover"


def work(fn, *a):
    if not lock.acquire(blocking=False):
        return False, "busy: %s" % busy["what"]
    try:
        busy["what"] = NAMES.get(fn.__name__, fn.__name__)
        return fn(*a)
    except Exception as e:
        log("failed", fn.__name__, repr(e))
        status("error: %s" % e)
        return False, str(e)
    finally:
        busy["what"] = ""
        lock.release()


def _install_file(path, name):
    """Install path, merging a bundle APK first when it is one."""
    try:
        kind = bundleapk.detect_bundle(path)
    except Exception:
        kind = "unknown"
    if kind in ("apks", "apks-bundletool", "xapk"):
        merged = os.path.join(WORK, "merged.apk")
        try:
            try:
                out, rep = bundleapk.merge_to_apk(path, merged)
                entry, resources = bundleapk.density_apk(path, out)
            except (bundleapk.BundleError, ValueError) as e:
                return False, str(e)
            if entry:
                rep["picked"].append(entry)
            ok, msg = install_apk(out, name, resources, compact=True)
            if ok:
                picked = ", ".join(rep.get("picked") or []) or "base only"
                msg = "%s (bundle: %s)" % (msg, picked)
            return ok, msg
        finally:
            try:
                os.remove(merged)
            except OSError:
                pass
    if kind == "aab":
        return False, ("App Bundle (.aab) cannot be installed directly - convert it "
                       "to .apks with bundletool (bundletool build-apks) on a PC and upload that instead.")
    abis = _apk_abis(path)
    if abis and not abis & {"armeabi-v7a", "armeabi"}:
        return False, ("This APK is for %s only, and the TV needs 32-bit ARM. Download the armeabi-v7a "
                       "(or universal) version of the app." % ", ".join(sorted(abis)))
    return install_apk(path, name, compact=True)


def _apk_abis(path):
    """the ABIs an APK ships native libraries for (lib/<abi>/*.so), empty for an APK without native code"""
    import zipfile
    try:
        with zipfile.ZipFile(path) as z:
            return {n.split("/")[1] for n in z.namelist() if n.startswith("lib/") and n.endswith(".so") and n.count("/") >= 2}
    except (OSError, zipfile.BadZipFile):
        return set()


def _receive(source, dest, length):
    """For HTTP uploads read exactly the body, never the following request."""
    if length is not None and not 0 < length <= MAX_APK:
        raise ValueError("file too big or empty")
    received = 0
    while length is None or received < length:
        block = source.read(65536 if length is None else min(65536, length - received))
        if not block:
            if not received or length is not None:
                raise ValueError("incomplete transfer")
            break
        received += len(block)
        if received > MAX_APK:
            raise ValueError("file too big")
        dest.write(block)
    dest.flush()


def _open_url(url, timeout):
    """GET url; spaces and letters outside ASCII in its path are encoded the way a browser does it"""
    parts = urllib.parse.urlsplit(url)
    safe = "%/:=&?~+!$,;'@()*[]"
    url = parts._replace(path=urllib.parse.quote(parts.path, safe), query=urllib.parse.quote(parts.query, safe)).geturl()
    return urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "webosatl-nr/1"}), timeout=timeout)


def code_link(code):
    """(ok, link or message) for a Downloader code: a number in AFTVnews' public link shortener. Its page names the link
    and then goes there. Nothing is downloaded here: the page shows the link first, one wrong digit is another app."""
    if not re.fullmatch(r"[0-9]{1,12}", code):
        return False, "A Downloader code has only numbers"
    try:
        with _open_url(CODE_SITE + code, 20) as response:
            text = response.read(1 << 20).decode("utf-8", "replace")
        link = re.search(r'window\.location\s*=\s*("https?:(?:[^"\\\n]|\\.)+")', text)
        if link:
            return True, json.loads(link.group(1))
    except (OSError, ValueError, http.client.HTTPException) as e:
        return False, "Could not look up code %s: %s" % (code, e)
    if "that you entered" in text:
        return False, "Code %s does not exist. Check the number." % code
    return False, "aftvnews.com gave no link for code %s. Try again later or paste the link." % code


def from_url(url):
    if not re.match(r"^https?://", url or ""):
        return False, "need an http(s) URL"
    os.makedirs(WORK, exist_ok=True)
    status("downloading %s" % url[:80])
    with tempfile.NamedTemporaryFile(dir=WORK, suffix=".apk") as tmp:
        with _open_url(url, 60) as response:
            _receive(response, tmp, getattr(response, "length", None))
        tmp.seek(0)
        if tmp.read(512).lstrip(b"\xef\xbb\xbf \t\r\n").startswith(b"<"):
            return False, WEB_PAGE
        return _install_file(tmp.name, url.rsplit("/", 1)[-1][:60])


def from_upload(path, name):
    return _install_file(path, name)


# ------------------------------------------------------------------ web
_session_secret = secrets.token_hex(24)


def session_token():
    """login cookie value: valid for this run of the manager only (the secret lives in memory, the PIN is new)"""
    return hashlib.sha256((_session_secret + ":" + pin()).encode()).hexdigest()[:40]



class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def authed(self):
        return ("nrsid=" + session_token()) in (self.headers.get("Cookie") or "")

    def send(self, code, body, ctype="text/html; charset=utf-8", extra=None):
        b = body.encode() if isinstance(body, str) else body
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(b)))
        self.send_header("Cache-Control", "no-store")
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(b)

    def file(self, path, ctype="image/png"):
        try:
            with open(path, "rb") as f:
                return self.send(200, f.read(), ctype)
        except OSError:
            return self.send(404, "", "text/plain")

    def do_GET(self):
        u = urllib.parse.urlparse(self.path)
        if u.path == "/logo.png":
            return self.file(os.path.join(D, "bin", "logo.png"))
        if not self.authed():
            if u.path == "/api/state":
                return self.send(200, json.dumps({"auth": False}), "application/json")
            return self.send(200, LOGIN % (CSS, ""))
        if u.path == "/icon":
            i = urllib.parse.parse_qs(u.query).get("id", [""])[0]
            if i.startswith(PREFIX) and "/" not in i:
                return self.file(os.path.join(APPS, i, "icon.png"))
            return self.send(404, "", "text/plain")
        if u.path in ("/api/report", "/api/summary"):
            try:
                with _report_lock:  # one at a time: each takes a while on a slow TV
                    z, summary, name = problem_report(urllib.parse.parse_qs(u.query).get("id", [""])[0])
            except LookupError:
                return self.send(404, "no such app", "text/plain")
            except Exception as e:
                log("report failed", repr(e))
                return self.send(500, "The report could not be made: %r" % e, "text/plain; charset=utf-8")
            if u.path == "/api/summary":
                return self.send(200, summary, "text/plain; charset=utf-8")
            return self.send(200, z, "application/zip", {"Content-Disposition": 'attachment; filename="%s"' % name})
        if u.path == "/api/state":
            try:
                st = open(STATUS).read()
            except OSError:
                st = ""
            lines = st.strip().splitlines()
            return self.send(200, json.dumps({"apps": installed(), "busy": busy["what"],
                                              "status": "\n".join(reversed(lines)),
                                              "storage": storage_status(),
                                              "general": read_general(),
                                              "plugins": drm_plugins.installed_plugins(D, RUN),
                                              "legacy": legacy_items()}), "application/json")
        self.send(200, PAGE % {"css": CSS})

    def do_POST(self):
        path = urllib.parse.urlparse(self.path)
        n = int(self.headers.get("Content-Length") or 0)
        if path.path == "/pin":
            body = self.rfile.read(min(n, 1000)).decode(errors="replace")
            result, left = pin_attempt(urllib.parse.parse_qs(body).get("pin", [""])[0])
            if result == "ok":
                return self.send(303, "", extra={"Location": "/", "Set-Cookie": "nrsid=%s; Path=/; HttpOnly; SameSite=Strict" % session_token()})
            if result == "locked":
                m = max(1, int((left + 59) // 60))
                return self.send(200, LOGIN % (CSS, "<p class='msg err'>Too many wrong PINs — try again in %d minute%s</p>" % (m, "" if m == 1 else "s")))
            return self.send(200, LOGIN % (CSS, "<p class='msg err'>Wrong PIN</p>"))
        if not self.authed():
            return self.send(403, json.dumps({"ok": False, "msg": "PIN needed (reload the page)"}), "application/json")
        more = {}  # beside ok and msg in the reply
        if path.path == "/api/drm/upload":
            if n <= 0 or n > MAX_PLUGIN:
                return self.send(400, json.dumps({"ok": False, "msg": "plugin file too big or empty"}), "application/json")
            if lock.locked():
                left = n
                while left > 0:
                    block = self.rfile.read(min(left, 65536))
                    if not block:
                        break
                    left -= len(block)
                return self.send(200, json.dumps({"ok": False, "msg": "busy: %s" % busy["what"]}), "application/json")
            os.makedirs(WORK, exist_ok=True)
            name = urllib.parse.parse_qs(path.query).get("name", ["plugin.tar.gz"])[0][:60]
            status("receiving DRM plugin %s (%.1f MB)" % (name, n / 1048576.0))
            try:
                with tempfile.NamedTemporaryFile(dir=WORK, prefix="drm-", suffix=".upload") as tmp:
                    _receive(self.rfile, tmp, n)
                    ok, msg = work(drm_plugins.install_plugin, tmp.name, D, RUN, name)
            except (ValueError, OSError) as exc:
                ok, msg = False, str(exc)
        elif path.path == "/api/upload":
            if n <= 0 or n > MAX_APK:
                return self.send(400, json.dumps({"ok": False, "msg": "file too big or empty"}), "application/json")
            if lock.locked():
                left = n  # read it all: a reply before the end of the body reaches the page as a lost connection
                while left > 0:
                    block = self.rfile.read(min(left, 65536))
                    if not block:
                        break
                    left -= len(block)
                return self.send(200, json.dumps({"ok": False, "msg": "busy: %s" % busy["what"]}), "application/json")
            os.makedirs(WORK, exist_ok=True)
            name = urllib.parse.parse_qs(path.query).get("name", ["upload.apk"])[0][:60]
            status("receiving %s (%.1f MB)" % (name, n / 1048576.0))
            try:
                with tempfile.NamedTemporaryFile(dir=WORK, prefix="up-", suffix=".apk") as tmp:
                    _receive(self.rfile, tmp, n)
                    ok, msg = work(from_upload, tmp.name, name)
            except (ValueError, OSError) as exc:
                ok, msg = False, str(exc)
        else:
            try:
                body = json.loads(self.rfile.read(min(n, 10000)) or b"{}")
            except ValueError:
                body = {}
            if path.path == "/api/url":
                ok, msg = work(from_url, str(body.get("url", "")).strip())
                if msg == WEB_PAGE:
                    more["page"] = True
            elif path.path == "/api/code":
                ok, msg = code_link(str(body.get("code", "")))
                if ok:
                    more["url"], msg = msg, ""
            elif path.path == "/api/remove":
                ok, msg = work(remove_app, str(body.get("id", "")))
            elif path.path == "/api/remove-all":
                ok, msg = work(remove_all_apps)
            elif path.path == "/api/legacy-remove":
                ok, msg = work(remove_legacy, str(body.get("id", "")), str(body.get("drive", "")),
                               str(body.get("kind", "")))
            elif path.path == "/api/rebuild":
                ok, msg = work(rebuild_app, str(body.get("id", "")))
            elif path.path == "/api/extra":
                ok, msg = extra_logging(str(body.get("id", "")), body.get("on", True) not in (False, 0, "0", "off", "false"))
            elif path.path == "/api/storage/use":
                ok, msg = work(claim_usb_drive, str(body.get("mount", "")))
            elif path.path == "/api/storage/move":
                ok, msg = work(storage_move, str(body.get("id", "")), str(body.get("to", "")))
            elif path.path == "/api/general":
                ok, msg = set_general(body.get("memguard") if body.get("memguard") in ("on", "off") else None)
            elif path.path == "/api/drm/remove":
                ok, msg = work(drm_plugins.remove_plugin, D, RUN, str(body.get("name", "")))
            elif path.path == "/api/settings" and "startup" in body:
                ok, msg = work(set_startup, str(body.get("id", "")), body.get("startup"))
            elif path.path == "/api/settings":
                ok, msg = set_settings(str(body.get("id", "")), body.get("dpad"),
                                       body.get("cursor") if isinstance(body.get("cursor"), bool) else None,
                                       body.get("hw") if isinstance(body.get("hw"), bool) else None,
                                       body.get("skia") if isinstance(body.get("skia"), bool) or body.get("skia") in ("off", "on", "gpu") else None,
                                       body.get("av") if body.get("av") in ("old", "new") else None, buffers=body.get("buffers"), mic=body.get("mic"), uhd=body.get("uhd"))
            else:
                return self.send(404, json.dumps({"ok": False, "msg": "?"}), "application/json")
        self.send(200, json.dumps(dict(more, ok=ok, msg=msg)), "application/json")


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def main():
    os.makedirs(WORK, exist_ok=True)
    for f in os.listdir(WORK):  # leftovers of a killed run
        try:
            os.remove(os.path.join(WORK, f))
        except OSError:
            pass
    write_general(read_general())  # the General settings' file for the apps' launchers: the defaults, or kept as set
    srv = Server(("0.0.0.0", PORT), H)
    url = "http://%s:%d" % (tv_ip(), PORT)
    # Plugin probes can take their full timeout on a broken plugin; never delay the page for them.
    def _refresh_drm_plugins():
        try:
            drm_plugins.refresh(D, RUN)
        except Exception as e:
            log("drm_plugins refresh:", repr(e))
    threading.Thread(target=_refresh_drm_plugins, daemon=True).start()
    # the TV window shows the QR code next to the address (written before run/url: a new address makes the window
    # load the code again). Both are best effort: with the flash full the page must still start.
    png = report.qr_png(url + "/", scale=7)
    for name, data in (("qr.png", png), ("url", (url + "\n").encode())):
        if not data:
            continue
        try:
            with open(os.path.join(RUN, name + ".tmp"), "wb") as f:
                f.write(data)
            os.replace(os.path.join(RUN, name + ".tmp"), os.path.join(RUN, name))
        except OSError as e:
            log(name, "not written:", e)
            try:
                os.remove(os.path.join(RUN, name + ".tmp"))
            except OSError:
                pass
    try:
        st = os.statvfs(RUN)
        if st.f_bavail * st.f_frsize < (20 << 20):
            status("the TV's app storage is almost full (%d MB free): remove an app" % (st.f_bavail * st.f_frsize >> 20))
    except OSError:
        pass
    # warn on the page if app data on USB can't be reached, instead of apps silently failing to start
    try:
        _rt_usb, _rt_target = runtime_on_usb()
        if _rt_usb and not runtime_available():
            status("the shared runtime is on the USB drive %s, which is not connected" % (_rt_target or "?"))
        else:
            for _a in installed():
                _on, _ok, _drv = _a["usb"]
                if _on and not _ok:
                    status("%s data is on the USB drive %s, which is not connected" % (_a["title"], _drv or "?"))
                elif _on and _ok and _a.get("usb_cache_bad"):
                    status("%s ART cache on USB holds empty files — move it back to internal storage" % _a["title"])
        # manager update (rule 2): a new runtime invalidates ART caches, so apps moved to USB under
        # an older runtime move home first — ART would otherwise recompile onto the drive and write
        # 0-byte cache files. The runtime each move was built against is in the app's run/usb-rt-identity.
        _ident = storage_files.runtime_identity(D)
        if _ident:
            for _a in installed():
                _on, _ok, _drv = _a["usb"]
                if not (_on and _ok):
                    continue
                try:
                    _was = open(os.path.join(APPS, _a["id"], "run", "usb-rt-identity")).read().strip()
                except OSError:
                    continue
                if _was and _was != _ident:
                    _good, _msg = move_app_to_internal(_a["id"])
                    log("manager update: moved", _a["id"], "home:", _good, _msg)
                    if _good:
                        status("%s moved back to internal storage (the manager was updated)" % _a["title"])
    except Exception as e:
        log("usb startup check:", repr(e))
    pin()
    try:  # the long-lived cookie secret of earlier versions
        os.remove(os.path.join(RUN, "secret"))
    except OSError:
        pass
    # /tmp/atlnr/atl is shared in sticky /tmp. A removed manager can leave it pointing at a deleted rt, and
    # another uid can't unlink it. Repair it if we can, otherwise say so on the page (a TV restart clears /tmp).
    try:
        if os.path.islink("/tmp/atlnr/atl") and not os.path.exists("/tmp/atlnr/atl"):
            try:
                os.unlink("/tmp/atlnr/atl")
                log("/tmp/atlnr/atl was dangling (removed manager); link removed, the next app start recreates it")
            except OSError:
                status("the shared runtime link is stuck on a removed manager — restart the TV, then open ATL WebOS again")
    except OSError:
        pass
    # dev/remove deletes the app folder but leaves the process running. If our folder is gone, stop instead
    # of holding :8792 and serving deleted files.
    def _watch_self():
        while True:
            time.sleep(15)
            if not os.path.isdir(D):
                log("manager folder is gone (uninstalled) — stopping")
                os._exit(0)
    threading.Thread(target=_watch_self, daemon=True).start()
    cleanup_helper_sync()  # uninstall cleanup: helper installed and armed with the current app list
    status("ready: %d apps installed" % len(installed()))
    threading.Thread(target=refresh_stale_caches, daemon=True).start()
    threading.Thread(target=tv_status_loop, daemon=True).start()  # the TV screen's lights; runs the GPU check first
    log("listening on", PORT)
    srv.serve_forever()


if __name__ == "__main__":
    main()
