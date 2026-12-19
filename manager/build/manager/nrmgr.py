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
import glob
import hashlib
import http.server
import io
import json
import os
import random
import re
import secrets
import shutil
import socket
import socketserver
import stat
import subprocess
import sys
import tarfile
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
busy = {"what": ""}
NAMES = {"from_url": "installing from a link", "from_upload": "installing an uploaded APK", "remove_app": "removing an app", "rebuild_app": "updating an app", "storage_move": "moving storage", "claim_usb_drive": "claiming a USB drive", "remove_all_apps": "removing all apps", "remove_legacy": "removing a leftover"}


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
def installed():
    out = []
    for d in sorted(os.listdir(APPS)):
        if not d.startswith(PREFIX):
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
                    "startup": st.get("STARTUP", "normal"),
                    "buffers": "small" if st.get("ENV_ATL_SKIA_MALLOC") == "0" else "auto",
                    "cursor": st.get("SOFTCURSOR", "1") != "0", "hw": st.get("HWDEC", "1") != "0", "skia": "off" if st.get("SKIA") == "0" else "gpu",
                    "av": "old" if st.get("ENV_ATL_AV_MODE", "B").upper() != "B" else "new",
                    "mb": round(size / 1048576.0, 1),
                    "ver": app_version(d) or "",
                    "xl": report.extra_requested(os.path.join(APPS, d, "run")),
                    "xl_once": not launcher_keeps_extra(d),
                    "usb": app_usb_state(d),
                    "usb_cache_bad": _usb_cache_has_zero_bytes(os.path.join(APPS, d))})
    return out


def app_version(appid):
    try:
        return json.load(open(os.path.join(APPS, appid, "appinfo.json"))).get("version")
    except (OSError, ValueError):
        return None


def read_settings(appid):
    st = {}
    try:
        for line in open(os.path.join(APPS, appid, "run", "settings.conf")):
            if "=" in line:
                k, v = line.rstrip("\n").split("=", 1)
                st[k] = v
    except OSError:
        pass
    return st


def set_settings(appid, dpad=None, cursor=None, hw=None, skia=None, av=None, startup=None, buffers=None):
    if not appid.startswith(PREFIX) or "/" in appid or not os.path.isdir(os.path.join(APPS, appid)):
        return False, "unknown app"
    st = read_settings(appid)
    if startup in ("normal", "speed"):
        st["STARTUP"] = startup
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
    p = os.path.join(APPS, appid, "run", "settings.conf")
    try:
        _publish(p, "".join("%s=%s\n" % kv for kv in sorted(st.items())), 0o644)
    except OSError as e:
        return False, "cannot save (%s)" % e
    if skia == "gpu":
        # An explicit GPU selection retries a previous per-app crash fallback once.
        off = os.path.join(APPS, appid, "run", "gpu-off")
        try:
            if os.path.isfile(off):
                os.remove(off)
                return True, "GPU drawing will retry on the next launch"
        except OSError:
            return False, "Cannot clear the previous GPU failure"
    return True, "saved: applies the next time the app starts"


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
    if on_usb and not ok:
        return False, "this app's data is on the USB drive %s, which is not connected — reconnect it to reinstall" % (drive or "?")
    if on_usb and not helper_moved(appid):
        good, msg = move_app_to_internal(appid)
        if not good:
            return False, "cannot rebuild: the app's data could not be moved back from USB (%s)" % msg
    os.makedirs(WORK, exist_ok=True)
    # Reinstall gives the GPU another try: run/gpu-off (set when the app ended within a minute on the GPU) stayed
    # after a reinstall, and only removing the app (and its data) cleared it (issue #17)
    gpu_off = os.path.join(APPS, appid, "run", "gpu-off")
    if os.path.exists(gpu_off):
        try:
            os.remove(gpu_off)
            log("rebuild %s: GPU on again (run/gpu-off removed)" % appid)
        except OSError:
            pass
    return install_apk(apk, appid, installed_density_split(appid))


def free_mb():
    try:
        st = os.statvfs(RUN)
        return st.f_bavail * st.f_frsize >> 20
    except OSError:
        return None


def room_for(apk_path, resource_size=0):
    """None if the TV has room to build, install and prepare this APK, else the message for the page. Counted: the
    IPK in run/work and the app folder (twice the APK), the native libraries and the verified dex the preparation
    writes (prepare_app: what the first start used to add), the shared runtime cache once, and a margin."""
    apk = os.path.getsize(apk_path)
    try:
        _libs, nlib, ndex = _apk_parts(apk_path)
    except Exception:
        nlib, ndex = 0, apk
    shared = 0 if _shared_dir_ok(os.path.join(SHARED, _stamp_key(prep_stamp()))) else 10 << 20
    need = ((2 * (apk + resource_size) + nlib + ndex + shared) >> 20) + 20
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
    of the APK's dex files (a verify-only vdex holds about the dex)"""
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
    return libs, nlib, ndex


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
                _remove_tree(os.path.join(SHARED, n))
        tmp = d + ".tmp"
        _remove_tree(tmp)
        os.makedirs(tmp)
        for j in RT_JARS:
            if not _dex2oat(RT_DEX_DIR + "/" + j, tmp):
                _remove_tree(tmp)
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
            speed = read_settings(appid).get("STARTUP") == "speed"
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
            last = [l for l in f.read().splitlines() if l.strip()][-1]
        return '"ev": "start"' in last
    except (OSError, IndexError):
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
# the ART cache inside an app folder (relative to the app dir)
ART_CACHE = os.path.join("run", "home", ".cache", "art", "arm")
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

# LG's signed jail configs (developer.lge.com, the files Developer Mode apps use), per webOS major.minor release:
# (size in bytes, md5). Every one carries mountusbdir (USB sticks in the app jail). Taken from LG on 2026-12-05 for
# webOS 3.0 to 12.9, each signature verified (openssl smime); releases with the same file share a row's values.
# A pair is used only when it matches its release's row: never edit the files, any change breaks LG's signature.
KNOWN_JAIL_FILES = {
    "3.0": (12711, "410cb71a593449bcaccf000134592c87"),
    "3.1": (12711, "410cb71a593449bcaccf000134592c87"),
    "3.2": (12711, "410cb71a593449bcaccf000134592c87"),
    "3.3": (12711, "410cb71a593449bcaccf000134592c87"),
    "3.4": (12711, "410cb71a593449bcaccf000134592c87"),
    "3.5": (12711, "410cb71a593449bcaccf000134592c87"),
    "3.6": (12711, "410cb71a593449bcaccf000134592c87"),
    "3.7": (12711, "410cb71a593449bcaccf000134592c87"),
    "3.8": (12711, "410cb71a593449bcaccf000134592c87"),
    "3.9": (12711, "410cb71a593449bcaccf000134592c87"),
    "4.0": (12711, "410cb71a593449bcaccf000134592c87"),
    "4.1": (12711, "410cb71a593449bcaccf000134592c87"),
    "4.2": (12711, "410cb71a593449bcaccf000134592c87"),
    "4.3": (12711, "410cb71a593449bcaccf000134592c87"),
    "4.4": (12711, "410cb71a593449bcaccf000134592c87"),
    "4.5": (12711, "410cb71a593449bcaccf000134592c87"),
    "4.6": (12711, "410cb71a593449bcaccf000134592c87"),
    "4.7": (12711, "410cb71a593449bcaccf000134592c87"),
    "4.8": (12711, "410cb71a593449bcaccf000134592c87"),
    "4.9": (12711, "410cb71a593449bcaccf000134592c87"),
    "5.0": (12711, "410cb71a593449bcaccf000134592c87"),
    "5.1": (12706, "5d7600be24998f1fb2d07fc52add55f9"),
    "5.2": (12706, "5d7600be24998f1fb2d07fc52add55f9"),
    "5.3": (12706, "5d7600be24998f1fb2d07fc52add55f9"),
    "5.4": (12706, "5d7600be24998f1fb2d07fc52add55f9"),
    "5.5": (12706, "5d7600be24998f1fb2d07fc52add55f9"),
    "5.6": (12706, "5d7600be24998f1fb2d07fc52add55f9"),
    "5.7": (12706, "5d7600be24998f1fb2d07fc52add55f9"),
    "5.8": (12706, "5d7600be24998f1fb2d07fc52add55f9"),
    "5.9": (12706, "5d7600be24998f1fb2d07fc52add55f9"),
    "6.0": (12706, "5d7600be24998f1fb2d07fc52add55f9"),
    "6.1": (13218, "c3e565cd828ab97ab9957c5252f34b55"),
    "6.2": (13218, "c3e565cd828ab97ab9957c5252f34b55"),
    "6.3": (13218, "c3e565cd828ab97ab9957c5252f34b55"),
    "6.4": (13218, "c3e565cd828ab97ab9957c5252f34b55"),
    "6.5": (13218, "c3e565cd828ab97ab9957c5252f34b55"),
    "6.6": (13218, "c3e565cd828ab97ab9957c5252f34b55"),
    "6.7": (13218, "c3e565cd828ab97ab9957c5252f34b55"),
    "6.8": (13218, "c3e565cd828ab97ab9957c5252f34b55"),
    "6.9": (13218, "c3e565cd828ab97ab9957c5252f34b55"),
    "7.0": (13218, "c3e565cd828ab97ab9957c5252f34b55"),
    "7.1": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "7.2": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "7.3": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "7.4": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "7.5": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "7.6": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "7.7": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "7.8": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "7.9": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "8.0": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "8.1": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "8.2": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "8.3": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "8.4": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "8.5": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "8.6": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "8.7": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "8.8": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "8.9": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "9.0": (13658, "032f5777ec3a35db01d64e43678c03e5"),
    "9.1": (13755, "2458053fabeb8110a066951fd254f975"),
    "9.2": (13755, "2458053fabeb8110a066951fd254f975"),
    "9.3": (13755, "2458053fabeb8110a066951fd254f975"),
    "9.4": (13755, "2458053fabeb8110a066951fd254f975"),
    "9.5": (13755, "2458053fabeb8110a066951fd254f975"),
    "9.6": (13755, "2458053fabeb8110a066951fd254f975"),
    "9.7": (13755, "2458053fabeb8110a066951fd254f975"),
    "9.8": (13755, "2458053fabeb8110a066951fd254f975"),
    "9.9": (13755, "2458053fabeb8110a066951fd254f975"),
    "10.0": (12711, "410cb71a593449bcaccf000134592c87"),
    "10.1": (14199, "46922cc48f679ff69b49a34978279570"),
    "10.2": (14199, "46922cc48f679ff69b49a34978279570"),
    "10.3": (14199, "46922cc48f679ff69b49a34978279570"),
    "10.4": (14199, "46922cc48f679ff69b49a34978279570"),
    "10.5": (14199, "46922cc48f679ff69b49a34978279570"),
    "10.6": (14199, "46922cc48f679ff69b49a34978279570"),
    "10.7": (14199, "46922cc48f679ff69b49a34978279570"),
    "10.8": (14199, "46922cc48f679ff69b49a34978279570"),
    "10.9": (14199, "46922cc48f679ff69b49a34978279570"),
    "11.0": (14199, "46922cc48f679ff69b49a34978279570"),
    "11.1": (14457, "7a7e166c4752c1f6af59530c54e74515"),
    "11.2": (14457, "7a7e166c4752c1f6af59530c54e74515"),
    "11.3": (14457, "7a7e166c4752c1f6af59530c54e74515"),
    "11.4": (14457, "7a7e166c4752c1f6af59530c54e74515"),
    "11.5": (14457, "7a7e166c4752c1f6af59530c54e74515"),
    "11.6": (14457, "7a7e166c4752c1f6af59530c54e74515"),
    "11.7": (14457, "7a7e166c4752c1f6af59530c54e74515"),
    "11.8": (14457, "7a7e166c4752c1f6af59530c54e74515"),
    "11.9": (14457, "7a7e166c4752c1f6af59530c54e74515"),
    "12.0": (14457, "7a7e166c4752c1f6af59530c54e74515"),
    "12.1": (14477, "b88268487d8428a29abdbfd4aa70f7f8"),
    "12.2": (14477, "b88268487d8428a29abdbfd4aa70f7f8"),
    "12.3": (14477, "b88268487d8428a29abdbfd4aa70f7f8"),
    "12.4": (14477, "b88268487d8428a29abdbfd4aa70f7f8"),
    "12.5": (14477, "b88268487d8428a29abdbfd4aa70f7f8"),
    "12.6": (14477, "b88268487d8428a29abdbfd4aa70f7f8"),
    "12.7": (14477, "b88268487d8428a29abdbfd4aa70f7f8"),
    "12.8": (14477, "b88268487d8428a29abdbfd4aa70f7f8"),
    "12.9": (14477, "b88268487d8428a29abdbfd4aa70f7f8"),
}


def jail_key(release):
    """the KNOWN_JAIL_FILES key of a webOS release ("5.6.2" -> "5.6", "10.3.2" -> "10.3"), or None"""
    parts = (release or "").split(".")
    if len(parts) < 2 or not parts[0].isdigit() or not parts[1].isdigit():
        return None
    k = "%d.%d" % (int(parts[0]), int(parts[1]))
    return k if k in KNOWN_JAIL_FILES else None


JAIL_URL = "https://developer.lge.com/common/file/DownloadFile.dev?sdkVersion=%s&fileType=%s"
_jail_cache = {"at": 0.0}


NYX_OS_INFO = "/var/run/nyx/os_info.json"
OS_RELEASE = "/etc/os-release"


def webos_release():
    """this TV's webOS release (e.g. "10.3.2"): /var/run/nyx/os_info.json first, falling back to
    /etc/os-release VERSION_ID (twin2 has no nyx file, but os-release says 10.3.1; a real TV has
    both). None only when neither source can be read — jail_files() then keeps the move feature
    off and the page says why."""
    try:
        info = json.load(open(NYX_OS_INFO))
        rel = info.get("webos_release") or info.get("webos_version") or ""
        if rel.strip():
            return rel.strip()
    except (OSError, ValueError):
        pass
    try:
        for line in open(OS_RELEASE):
            key, _sep, val = line.strip().partition("=")
            if key == "VERSION_ID":
                val = val.strip().strip('"').strip("'")
                if val:
                    return val
    except OSError:
        pass
    return None


def _file_md5(path):
    import hashlib
    h = hashlib.md5()
    with open(path, "rb") as f:
        while True:
            b = f.read(1 << 20)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def _jail_sig_ok(conf_path, sig_path):
    """openssl smime check of LG's PKCS#7 signature. True/False when openssl runs, None when it
    cannot (no openssl in the jail): the caller then relies on the size+md5 check alone."""
    try:
        r = subprocess.run(["openssl", "smime", "-verify", "-noverify", "-inform", "pem",
                            "-in", sig_path, "-content", conf_path],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=30)
        return r.returncode == 0
    except (OSError, subprocess.SubprocessError):
        return None


def _jail_pair_ok(conf_path, sig_path, release):
    """True if the pair is LG's known signed file for this release (size + md5), and its signature
    also verifies when openssl is available to check it. Never edit the files: any change breaks
    the signature and jailer ignores them."""
    known = KNOWN_JAIL_FILES.get(jail_key(release) or "")
    if not known:
        return False
    try:
        if os.path.getsize(conf_path) != known[0]:
            return False
        if _file_md5(conf_path) != known[1]:
            return False
        if not os.path.isfile(sig_path):
            return False
    except OSError:
        return False
    return _jail_sig_ok(conf_path, sig_path) is not False


# The jail files ATL apps were tested with on a TV (LG's file for webOS 10.0 to 11.0). Every other release's file
# stays out of the apps until it is tested: webOS 11.2's made LG's jailer fail ("SETUP_JAIL_FAIL copyFile failed",
# issue #10), so the app went back to Home at once and never started. Without the files an app runs, only the move
# to USB is off.
TESTED_JAIL_MD5 = ("46922cc48f679ff69b49a34978279570",)


def jail_files():
    """(conf_path, sig_path) of LG's signed jail config for this TV's webOS release when ATL apps were tested with
    that file (TESTED_JAIL_MD5), or (None, reason)"""
    conf, sig = lg_jail_files()
    if conf and _file_md5(conf) not in TESTED_JAIL_MD5:
        return None, ("LG's jail file for webOS %s is not tested with ATL apps yet (on webOS 11.2 it stopped apps "
                      "from starting), so apps are built without it" % webos_release())
    return conf, sig


def lg_jail_files():
    """(conf_path, sig_path) of LG's signed jail config for this TV's webOS release, or (None, reason).
    Order: the cached pair in run/ (verified), else the pair build.sh shipped in the manager's own
    folder (LG's 10.3 file) when it is this release's file, else a fresh download from LG
    (verified, throttled to once an hour). A pair that cannot be verified is never used: the move
    feature stays off and the page says why."""
    release = webos_release()
    cached_conf = os.path.join(RUN, "jail_app.conf")
    cached_sig = os.path.join(RUN, "jail_app.conf.sig")
    if os.path.isfile(cached_conf) and os.path.isfile(cached_sig) and _jail_pair_ok(cached_conf, cached_sig, release):
        return cached_conf, cached_sig
    bundled_conf = os.path.join(D, "jail_app.conf")
    bundled_sig = os.path.join(D, "jail_app.conf.sig")
    if jail_key(release) and _jail_pair_ok(bundled_conf, bundled_sig, release):
        return bundled_conf, bundled_sig
    if release and time.time() - _jail_cache["at"] > 3600:
        _jail_cache["at"] = time.time()
        try:
            for kind, path in (("conf", cached_conf), ("sig", cached_sig)):
                req = urllib.request.Request(JAIL_URL % (urllib.parse.quote(release), kind),
                                            headers={"User-Agent": "webOS-ATL"})
                with urllib.request.urlopen(req, timeout=20) as r, open(path + ".tmp", "wb") as f:
                    shutil.copyfileobj(r, f)
                os.replace(path + ".tmp", path)
            if _jail_pair_ok(cached_conf, cached_sig, release):
                return cached_conf, cached_sig
            log("jail files: download for", release, "did not match the known file; ignoring it")
        except Exception as e:
            log("jail files: download for", release, "failed:", repr(e))
    if not release:
        return None, "cannot read this TV's webOS release, so no jail files can be checked"
    if not jail_key(release):
        return None, "no known LG jail files for webOS %s" % release
    return None, "no verified jail files for webOS %s (the LG download failed; tried again within an hour)" % release


def _rt_identity():
    """the shared runtime's identity: the rt/IMAGE name plus the sha256 of the boot image
    (rt/atl/lib/java/dex/art/oat/arm/boot.art and boot.oat). Two builds can share the IMAGE
    name while differing in boot.art/boot.oat, and that difference invalidates every ART
    cache (D3: the broken and fixed 0.2.100 slims shared a name but differed in exactly
    those two files, and the startup move-home check stayed silent). A boot file that is
    absent or unreadable contributes an empty slot (name-only for that file) — the
    identity never fails. Old name-only records won't match, which safely triggers one
    move-home. "" if the IMAGE name itself is unreadable."""
    try:
        name = open(os.path.join(D, "rt", "IMAGE")).read().strip()
    except OSError:
        return ""
    parts = [name]
    for rel in ("atl/lib/java/dex/art/oat/arm/boot.art",
                "atl/lib/java/dex/art/oat/arm/boot.oat"):
        try:
            parts.append(_file_sha256(os.path.join(D, "rt", rel)))
        except OSError:
            parts.append("")
    return "|".join(parts)


def _art_cache_complete(d):
    """True if the app folder d holds a complete ART cache that is safe to move (rule 1): the app has
    launched at least once since its last install or rebuild (run/runs.log exists), classes.vdex for
    app.apk exists and is not empty, and no cache file is 0 bytes (ART writing straight onto USB
    makes 0-byte files — never move that). A cache that is already a symlink is not complete here.
    ART names the vdex with the full @-escaped APK path
    (media@developer@apps@usr@palm@applications@<appid>@app.apk@classes.vdex); the literal
    "app.apk@classes.vdex" never exists, so matching it refused every real cache (D1)."""
    cache = os.path.join(d, ART_CACHE)
    if os.path.islink(cache) or not os.path.isdir(cache):
        return False
    # the vdex file is <full-@-escaped-apk-path>@app.apk@classes.vdex; match *@app.apk@classes.vdex
    # (the glob also matches the bare literal name) and require the match to be non-empty
    try:
        vdex = [n for n in os.listdir(cache) if n.endswith("@app.apk@classes.vdex")]
    except OSError:
        return False
    if not vdex:
        return False
    try:
        if any(os.path.getsize(os.path.join(cache, n)) <= 0 for n in vdex):
            return False
    except OSError:
        return False
    try:
        if os.path.getsize(os.path.join(d, "run", "runs.log")) <= 0:
            return False
    except OSError:
        return False
    for root, _dirs, files in os.walk(cache):
        for name in files:
            try:
                if os.path.getsize(os.path.join(root, name)) == 0:
                    return False
            except OSError:
                return False
    return True


def _usb_cache_has_zero_bytes(d):
    """True if the app folder d has its ART cache on USB (a symlink) and any file in it is 0 bytes:
    the cache ART wrote straight onto the drive, unusable (rule 2 safety net)."""
    cache = os.path.join(d, ART_CACHE)
    if not os.path.islink(cache):
        return False
    target = os.path.realpath(cache)
    for root, _dirs, files in os.walk(target):
        for name in files:
            try:
                if os.path.getsize(os.path.join(root, name)) == 0:
                    return True
            except OSError:
                pass
    return False


def _tree_stats(path):
    """(file count, total bytes) under a path (a single file counts as 1)"""
    if os.path.isfile(path) and not os.path.islink(path):
        return 1, os.path.getsize(path)
    n = total = 0
    for root, _dirs, files in os.walk(path):
        for name in files:
            try:
                total += os.path.getsize(os.path.join(root, name))
                n += 1
            except OSError:
                pass
    return n, total


def _file_sha256(path):
    import hashlib
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            b = f.read(1 << 20)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def _copy_file_best_effort(src, dst):
    """copy one file's content to dst, mode best-effort (D2, second half): shutil.copy
    is copyfile + copymode, and copymode's chmod EPERMs on FAT32/exFAT/NTFS for the
    unprivileged manager (proven live on twin2 as uid 6107) — so a plain shutil.copy
    to USB raises even though the content copied fine, and the caller records the entry
    as skipped and aborts the move. Content is what the move verifies, not metadata."""
    shutil.copyfile(src, dst)
    try:
        shutil.copymode(src, dst)
    except OSError:
        pass


def _copytree_tolerant(src, dst, skipped):
    """copytree that never dies on one unreadable entry: entries the manager cannot read (e.g. an app-owned
    0700 tree under run/home) are skipped and recorded in `skipped` as (path, reason) instead of aborting the
    whole copy with a bare EACCES. Symlinks are re-created as symlinks, FIFOs are re-created, sockets and
    device nodes are skipped (they cannot live on the drive). The caller must NOT treat a copy with skipped
    entries as complete — _move_one refuses to switch to it (see below); the list exists so the failure can
    name the exact paths and the remedy instead of failing blind."""
    try:
        os.makedirs(dst, exist_ok=True)
    except OSError as e:
        skipped.append((src, str(e)))
        return
    try:
        names = os.listdir(src)
    except OSError as e:
        skipped.append((src, str(e)))
        return
    for name in names:
        s = os.path.join(src, name)
        d = os.path.join(dst, name)
        try:
            st = os.lstat(s)
        except OSError as e:
            skipped.append((s, str(e)))
            continue
        try:
            if stat.S_ISLNK(st.st_mode):
                os.symlink(os.readlink(s), d)
            elif stat.S_ISDIR(st.st_mode):
                _copytree_tolerant(s, d, skipped)
            elif stat.S_ISREG(st.st_mode):
                # copy content, not copy2: FAT/exFAT/NTFS cannot take ownership or
                # timestamps, and copystat fails there; the mode copy is best-effort
                # (shutil.copy's copymode chmod EPERMs on these filesystems — D2)
                _copy_file_best_effort(s, d)
            elif stat.S_ISFIFO(st.st_mode):
                os.mkfifo(d)
            else:
                skipped.append((s, "unsupported file type"))
        except OSError as e:
            skipped.append((s, str(e)))


def _copy_to_usb(src, dst):
    """copy a file or dir to dst (which must not exist yet); returns (file count, bytes, skipped).
    `skipped` lists entries that could not be read (see _copytree_tolerant) — a non-empty list means the
    copy is partial and the caller must not switch to it. Never raises for an unreadable entry."""
    skipped = []
    if os.path.isdir(src) and not os.path.islink(src):
        _copytree_tolerant(src, dst, skipped)
    elif os.path.islink(src):
        try:
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            os.symlink(os.readlink(src), dst)
        except OSError as e:
            skipped.append((src, str(e)))
    else:
        try:
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            _copy_file_best_effort(src, dst)  # copy, not copy2: see _copytree_tolerant
        except OSError as e:
            skipped.append((src, str(e)))
    return _tree_stats(dst) + (skipped,)


def _remove_tree(path):
    """best-effort removal of a file, symlink or dir tree (a partial USB copy left by a failed move, or the
    renamed-aside backup after a successful switch). Retries an entry after chmod'ing it writable: a tree the
    manager itself copied can hold mode-000 files, which rmtree would otherwise fail to unlink. Entries
    owned by another uid stay behind (only the owner can chmod them) — callers must not assume success."""
    if os.path.islink(path) or not os.path.isdir(path):
        try:
            os.remove(path)
        except OSError:
            pass
        return

    def _onerr(fn, p, _exc):
        try:
            os.chmod(p, 0o700)
            fn(p)
        except OSError:
            pass

    try:
        shutil.rmtree(path, onerror=_onerr)
    except OSError:
        pass


def _chmod_tree_world(path):
    """make a USB tree usable by every app user (each wrapper runs as its own uid): dirs 0777, files keep their
    execute bits and gain read+write for everyone"""
    if os.path.isfile(path) and not os.path.islink(path):
        try:
            mode = os.stat(path).st_mode
            os.chmod(path, (mode & 0o777) | 0o666)
        except OSError:
            pass
        return
    for root, _dirs, files in os.walk(path):
        try:
            os.chmod(root, 0o777)
        except OSError:
            pass
        for name in files:
            p = os.path.join(root, name)
            try:
                mode = os.stat(p).st_mode
                os.chmod(p, (mode & 0o777) | 0o666)
            except OSError:
                pass


def _move_one(src, dst):
    """move one file/dir to dst (on USB) and leave a symlink at src: copy, verify, switch, delete the old copy.
    Returns (ok, message). Never deletes the original before the copy is verified, and never leaves a partial
    USB copy behind: any failure after the copy removes dst, so a retry can work (0.1.8 left the copy and the
    retry died on "already exists on the USB drive"). A symlink whose target is gone is reported as missing,
    not as "already on USB" (0.1.8 compared realpaths without checking the target exists)."""
    if os.path.islink(src):
        if os.path.realpath(src) == os.path.realpath(dst):
            if os.path.exists(dst):
                return True, "already on USB"
            return False, ("%s is already on USB but its USB copy is missing — "
                           "reinstall the app to repair it" % os.path.basename(src))
        return False, "%s is already a symlink somewhere else" % os.path.basename(src)
    if not os.path.exists(src) and not os.path.islink(src):
        # a previous switch died after renaming src aside and before restoring it: the data sits in the
        # leftover .usb-bak — put it back instead of reporting "nothing to move". The newest backup holds
        # the data (an older one is a stale duplicate snapshot from a switch whose cleanup failed).
        bak0 = src + ".usb-bak"
        cands = [c for c in [bak0] + sorted(glob.glob(bak0 + ".*")) if os.path.lexists(c)]
        if cands:
            cands.sort(key=lambda p: os.path.getmtime(p))
            try:
                os.rename(cands[-1], src)
                log("move: restored leftover", cands[-1])
            except OSError:
                pass
    if not os.path.exists(src):
        return True, "nothing to move"
    if os.path.lexists(dst):
        # a stale copy from an earlier failed move: the original is intact at src, so drop it and retry
        log("move: removing stale USB copy", dst)
        _remove_tree(dst)
    n0, b0 = _tree_stats(src)
    sha0 = _file_sha256(src) if os.path.isfile(src) else None
    try:
        n1, b1, skipped = _copy_to_usb(src, dst)
    except OSError as e:
        return False, "copy failed (%s)" % e
    if skipped:
        _remove_tree(dst)
        shown = ", ".join(p for p, _e in skipped[:3])
        if len(skipped) > 3:
            shown += " (+%d more)" % (len(skipped) - 3)
        return False, ("copy skipped %d unreadable entries (%s): the app made them private to itself — "
                       "launch the app once so its launcher can make its data readable, then retry"
                       % (len(skipped), shown))
    if (n0, b0) != (n1, b1) or (sha0 and _file_sha256(dst) != sha0):
        _remove_tree(dst)
        return False, "copy did not verify (%d files/%d bytes -> %d files/%d bytes)" % (n0, b0, n1, b1)
    bak = src + ".usb-bak"
    if os.path.lexists(bak):
        # a stale backup from a switch whose cleanup failed (its tree holds dirs the manager could not
        # write): drop it if possible; if it cannot be dropped, use a fresh name so the switch cannot
        # fail with ENOTEMPTY — the stale copy is a duplicate snapshot, src is the live data
        _remove_tree(bak)
        if os.path.lexists(bak):
            bak = "%s.%d" % (bak, os.getpid())
    try:
        os.rename(src, bak)
        os.symlink(dst, src)
        if not os.path.exists(src):
            raise OSError("symlink does not resolve")
        _chmod_tree_world(dst)
    except OSError as e:
        try:
            if os.path.islink(src):
                os.remove(src)
            os.rename(bak, src)
        except OSError:
            pass
        _remove_tree(dst)
        return False, "switch failed (%s); the original is back" % e
    _remove_tree(bak)
    return True, "moved (%d files, %.1f MB)" % (n1, b1 / 1048576.0)


def _move_back(link, target):
    """reverse of _move_one: copy the USB content back to link's location and remove the USB copy.
    Like _move_one, a failed attempt leaves nothing behind: a stale .usb-back temp is dropped at entry and
    the temp is removed on copy/verify/switch failure, so a retry can work."""
    tmp = link + ".usb-back"
    if os.path.lexists(tmp):
        # a stale temp from an earlier failed move-back: link and target are intact, so dropping it is safe
        log("move-back: removing stale temp", tmp)
        _remove_tree(tmp)
    n0, b0 = _tree_stats(target)
    sha0 = _file_sha256(target) if os.path.isfile(target) else None
    try:
        n1, b1, skipped = _copy_to_usb(target, tmp)
    except OSError as e:
        return False, "copy failed (%s)" % e
    if skipped:
        _remove_tree(tmp)
        shown = ", ".join(p for p, _e in skipped[:3])
        if len(skipped) > 3:
            shown += " (+%d more)" % (len(skipped) - 3)
        return False, ("copy skipped %d unreadable entries (%s): the USB copy has entries the manager "
                       "cannot read — the copy stays on the USB drive" % (len(skipped), shown))
    if (n0, b0) != (n1, b1) or (sha0 and _file_sha256(tmp) != sha0):
        _remove_tree(tmp)
        return False, "copy did not verify"
    linkbak = link + ".usb-link"
    try:
        os.rename(link, linkbak)  # the symlink aside (rename works on symlinks, target untouched)
        os.rename(tmp, link)
    except OSError as e:
        try:
            os.rename(linkbak, link)
        except OSError:
            pass
        _remove_tree(tmp)
        return False, "switch failed (%s)" % e
    try:
        os.remove(linkbak)
    except OSError:
        pass
    _remove_tree(target)
    return True, "moved back (%d files, %.1f MB)" % (n1, b1 / 1048576.0)


def _usb_app_dir(drive, appid):
    return os.path.join(drive["mount"], USB_DIR, appid)


def app_usb_state(appid):
    """(on_usb, ok, drive) for one app: on_usb if its APK or its ART cache is a symlink under USB_ROOT,
    ok if every such symlink still resolves (the drive is connected), drive is the
    <USB_ROOT>/<dev>/<part> mount or None."""
    d = os.path.join(APPS, appid)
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
    if not _art_cache_complete(d):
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
        need += _tree_stats(cache)[1]
    free = _usb_free_mb(drive["mount"])
    if free is not None and (need >> 20) + 5 > free:
        return False, "not enough room on the USB drive (needs about %d MB, %d MB free)" % ((need >> 20) + 5, free)
    msgs, ok = [], True
    for label, srcp, dst in (("app.apk", apk, os.path.join(udir, "app.apk")),
                             ("ART cache", cache, os.path.join(udir, "art-arm"))):
        good, msg = _move_one(srcp, dst)
        msgs.append("%s: %s" % (label, msg))
        if not good:
            ok = False
            break
    if ok:
        # record which runtime this cache was built against: a manager update replaces rt/ and
        # invalidates it, and the startup check moves the app home first (rule 2)
        try:
            ident = _rt_identity()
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
    _chmod_tree_world(cache_dir)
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
        if not os.path.exists(target):
            msgs.append("%s: the USB copy is gone (is the drive connected?)" % label)
            ok = False
            continue
        good, msg = _move_back(srcp, target)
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
                     "usb_cache_bad": _usb_cache_has_zero_bytes(os.path.join(APPS, a["id"]))})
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
        files = [("manager/%s" % n, os.path.join(RUN, n))
                 for n in ("manager.log", "nrmgr.log", "nrmgr.out", "nrui.log", "shim.log")]
        files.append(("manager/gpu.txt", gpu_check().get("_raw", "").encode()))
        # each app's last run too (the end of each log), so one report covers every app
        for a in installed():
            r = os.path.join(APPS, a["id"], "run")
            for n in ("nr.log", "app.log", "shim.log", "vdec.log"):
                data = _log_tail(os.path.join(r, n), 393216)
                if data:
                    files.append(("apps/%s/%s" % (report.safe_name(a["title"]), n), data))
            files += webview_files(r, "apps/%s/" % report.safe_name(a["title"]))
        lay = engine_layout() if os.path.isfile("/usr/lib/libcbe.so") else None
        if lay:
            files.append(("webview-engine-layout.txt", lay))
        return report.tv_report(apps, fields, files)
    if not appid.startswith(PREFIX) or "/" in appid or not os.path.isdir(os.path.join(APPS, appid)):
        raise ValueError("unknown app")
    d = os.path.join(APPS, appid)
    r = os.path.join(d, "run")
    logs = [("app.log", r + "/app.log"), ("shim.log", r + "/shim.log"), ("vdec.log", r + "/vdec.log"),
            ("launcher.log", r + "/nr.log")]
    # the TV web engine of the app's WebViews: the helper's own log (steps, crash report), the engine's output and,
    # once the app has used it, the engine's class layouts read from this TV's libraries (engdump.py)
    files = [("manager-activity.log", report.lines_about(LOG, appid))] + webview_files(r)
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
# the app's ENV_ settings reads that file first. Rewritten like the stamp.
GENERAL_RUN = (b"""EXTRA=$( (sed -n 's/^ENV_//p' "$D/apk.conf"; """,
               b"""EXTRA=$( (sed -n 's/^ENV_//p' "$M/run/general.conf" 2>/dev/null; sed -n 's/^ENV_//p' "$D/apk.conf"; """)


INPUT_RUN = (
    (b'ATL_KEY_TRACE=4000 ', b'ATL_KEY_TRACE=4000 ATL_DPAD_DEBUG=1 ATL_SKIA_ROOT_STATS=1 '),
    (b'ATL_IS_TELEVISION=1 ATL_DENSITY=320 ', b'ATL_INPUT_FIFO="$R/ti.in" ATL_IS_TELEVISION=1 ATL_DENSITY=320 '),
    (b'DP=$(cv DPAD); [ "$DP" = mouse ]', b'DP=$(cv DPAD); [ -n "$DP" ] || DP=keys; [ "$DP" = mouse ]'),
)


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
    if GENERAL_RUN[0] in new and GENERAL_RUN[1].decode() in RUN_SH:
        new = new.replace(GENERAL_RUN[0], GENERAL_RUN[1], 1)
    for old, changed in INPUT_RUN:
        if old in new and changed not in new and changed.decode() in RUN_SH:
            new = new.replace(old, changed, 1)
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


def extra_logging(appid, on=True):
    if not appid.startswith(PREFIX) or "/" in appid or not os.path.isdir(os.path.join(APPS, appid, "run")):
        return False, "unknown app"
    try:
        report.request_extra(os.path.join(APPS, appid, "run"), on)
    except OSError as e:
        return False, "cannot save (%s)" % e
    if not on:
        return True, "extra logging is off from the next start of the app"
    if not helper_moved(appid) and not launcher_keeps_extra(appid):
        upgrade_launcher_extra(appid)
    if not launcher_keeps_extra(appid):
        return True, ("extra logging is on for the next start only: this app was installed by an older ATL WebOS, "
                      "tap Reinstall once so it stays on. Open the app on the TV, make the problem happen, then tap Get report")
    return True, ("extra logging is on for every start of the app until you turn it off: open the app on the TV, make "
                  "the problem happen, then tap Get report")


def app_id_for(pkg):
    slug = re.sub(r"[^a-z0-9]", "", (pkg or "app").lower())[-40:] or "app"
    return PREFIX + slug


RUN_SH = r"""#!/bin/sh
# bin/run.sh of a ATL WebOS no-root app (made by the manager io.github.sarahahzub.webosatl): starts the manager's shared ATL runtime
# with this app's APK. Data and logs are in this app's run/ folder. bin/run is atlvdec (the hardware video helper):
# started by SAM it execs this script; started here with a socket path it is the helper. LG's media pipeline only
# accepts (and shows the picture of) a player whose exe is the app's bin/run, the exe of the app's luna role.
D=$(cd "$(dirname "$0")/.." && pwd)
ID=$(basename "$D")
M=$(dirname "$D")/@MANAGER@
R=$D/run
ulimit -c 0
umask 022  # manager reads the launcher logs
# Application state belongs to the app UID. Only the ART cache stays at the
# manager-visible path for startup optimization, runtime updates and USB moves.
P=$R/private
private_state() (
	set -e
	umask 077
	[ ! -L "$R" ] && [ ! -L "$P" ] || exit 1
	if [ ! -d "$P" ]; then mkdir "$P"; fi
	cd -P "$P"
	# Some firmware resets all of /media/developer to 0777 at boot.
	# Work on the directory we entered. Never chmod a foreign directory.
	owner=$(id -u)
	[ "$(stat -c %u .)" = "$owner" ] || exit 1
	[ ! -L .ready ] || exit 1
	if [ "$(stat -c %a .)" != 700 ]; then
		chmod 700 . || exit 1
		[ "$(stat -c %a .)" = 700 ] || exit 1
	fi
	if [ ! -f .ready ]; then
		# Rename on the same filesystem. Never copy databases or replace
		# existing state. An interrupted migration resumes on the next start.
		for path in "$R/data" "$R/home" "$R/home/.cache" "$R/home/.cache/art" data home home/.cache; do
			[ ! -L "$path" ] || exit 1
		done
		if [ -d "$R/data" ]; then
			[ ! -e data ] || exit 1
			mv "$R/data" data
		fi
		mkdir -p data home/.cache
		# Move hidden preferences too. Leave the compiled code in place.
		for from in "$R/home" "$R/home/.cache"; do
			for src in "$from"/* "$from"/.[!.]* "$from"/..?*; do
				[ -e "$src" ] || [ -L "$src" ] || continue
				case "$src" in "$R/home/.cache"|"$R/home/.cache/art") continue;; esac
				dst=${src#"$R/"}
				[ ! -e "$dst" ] && [ ! -L "$dst" ] || exit 1
				mv "$src" "$dst"
			done
		done
		(umask 022; mkdir -p "$R/home/.cache/art")
		if [ ! -L home/.cache/art ]; then ln -s "$R/home/.cache/art" home/.cache/art; fi
		(set -C; : > .ready)
	fi
	# WebView stores cookies here. Keep its log files outside the profile
	# so the manager can still produce reports.
	[ ! -L "$R/cbe" ] && [ ! -L "$R/cbe/user-data" ] || exit 1
	if [ -d "$R/cbe/user-data" ]; then
		(cd -P "$R/cbe/user-data"; [ "$(stat -c %u .)" = "$owner" ] || exit 1; chmod 700 .)
	fi
	[ -d data ] && [ ! -L data ] && [ -d home ] && [ ! -L home ]
)
private_state
if [ "$?" -ne 0 ]; then echo "ATL: cannot open private app storage" >&2; exit 1; fi
# problem reports (manager page "Get report", report.py): the last 3 runs' logs are kept (<log>, .run1, .run2) and
# run/runs.log records each start and how it ended
rot() {
	[ -f "$1.run1" ] && mv -f "$1.run1" "$1.run2"
	if [ ! -f "$1" ]; then rm -f "$1.run1"; return; fi
	cat "$1.1" "$1" > "$1.t" 2>/dev/null; rm -f "$1" "$1.1"
	if [ "$(wc -c < "$1.t")" -gt 1048576 ]; then  # like report.rotate: the first 256 KB and the last 768 KB
		{ dd if="$1.t" bs=262144 count=1 2>/dev/null; printf '\n[... ATL WebOS: the middle of this run left out ...]\n'; tail -c 786432 "$1.t"; } > "$1.run1"
		rm -f "$1.t"
	else
		mv -f "$1.t" "$1.run1"
	fi
}
for f in nr app shim vdec; do [ -f "$R/$f.log.prev" ] && [ ! -f "$R/$f.log.run1" ] && mv -f "$R/$f.log.prev" "$R/$f.log.run1"; rot "$R/$f.log"; done
# the TV web engine helper's logs (run/cbe) get every run appended (each starts with a "---- helper start" line):
# their last 256 KB stay, rewritten in place (the engine appends to cbe.log while it runs)
cbetrim() { for f in "$R/cbe/cbe.log" "$R/cbe/atlcbe.log"; do
	[ -f "$f" ] && [ "$(wc -c < "$f")" -gt 262144 ] && tail -c 262144 "$f" > "$f.t" && cat "$f.t" > "$f"
	rm -f "$f.t"
done; }
up() { cut -d' ' -f1 /proc/uptime; }
rec() { [ -f "$R/runs.log" ] && tail -n 29 "$R/runs.log" > "$R/runs.log.tmp" && mv -f "$R/runs.log.tmp" "$R/runs.log"; echo "$1" >> "$R/runs.log"; }
# extra logging (the page's switch: extra-logging-on stays until it is turned off; extra-logging-next is an older
# page's request for one start): debug logs only, no behaviour change; logs may grow 4x before they are trimmed
LIM=524288; XENV=; XL=false
if [ -f "$R/extra-logging-on" ] || [ -f "$R/extra-logging-next" ]; then
	rm -f "$R/extra-logging-next"; : > "$R/extra-logging"; LIM=2097152; XL=true
	XENV="XDGSHIM_DEBUG=1 ATL_KEY_TRACE=4000 ATL_DPAD_DEBUG=1 ATL_SKIA_ROOT_STATS=1 ATL_TOUCH_DEBUG=1 ATL_HWDEC_DEBUG=1 ATLVDEC_SF_DEBUG=1 ATL_SWAPDIAG=1 ATLCBE_DEBUG=1"
else
	rm -f "$R/extra-logging"
fi
L=$R/nr.log
o() { echo "$(up) $*" >> "$L"; }
o "start $ID uid $(id -u) $(awk '/MemAvailable/{printf "avail=%dMB", $2/1024}' /proc/meminfo)${XENV:+ extra logging}"
rec "{\"ev\": \"start\", \"t\": $(date +%s), \"up\": $(up), \"extra\": $XL}"
# a toast names the problem on the TV (best effort: luna-send may be absent in the jail); the log line stays either way
toast() { for b in luna-send-pub luna-send; do command -v $b >/dev/null 2>&1 && $b -n 1 luna://com.webos.notification/createToast "{\"sourceId\":\"$ID\",\"message\":\"$1\"}" >/dev/null 2>&1 && return 0; done; return 0; }
title() { T=$(sed -n 's/.*"title"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$D/appinfo.json" 2>/dev/null | head -1); [ -n "$T" ] || T="$ID"; printf '%s' "$T" | tr -d '"\'; }
if [ ! -x "$M/rt/AppRun" ]; then
	o "the ATL WebOS manager (@MANAGER@) with the runtime is not installed"
	toast "ATL WebOS: $(title) needs the manager — reinstall ATL WebOS to use it"
	exit 1
fi
# the shared runtime link is a singleton in sticky /tmp: a removed manager can leave it dangling at a deleted rt,
# and this app's user cannot unlink another user's link. AppRun would fail on a missing ld-linux; say so instead.
if [ -L /tmp/atlnr/atl ] && [ ! -e /tmp/atlnr/atl ]; then
	rm -f /tmp/atlnr/atl 2>/dev/null
	if [ -L /tmp/atlnr/atl ]; then
		o "/tmp/atlnr/atl is dangling (a removed manager's runtime link) and cannot be replaced — restart the TV"
		toast "ATL WebOS: $(title) cannot start — restart the TV, then open ATL WebOS"
		exit 1
	fi
fi
# USB storage (rules 2 and 3): app.apk and the ART cache may live on a USB stick, as symlinks to it.
# The drive must be mounted before the app starts — a drive plugged in while the TV booted may be
# listed but not mounted. Refuse with a toast instead of letting ATL fail with "file doesn't seem
# to exist".
if [ -L "$D/app.apk" ] && [ ! -e "$D/app.apk" ]; then
	o "app.apk is a dangling symlink (the USB drive is not mounted)"
	toast "ATL WebOS: $(title) is on a USB drive — plug the USB drive in again"
	exit 1
fi
# Rule 2 safety net: ART writing straight onto USB makes 0-byte cache files. If the USB cache holds
# any, the cache is unusable — refuse so the manager page can offer the move back to internal.
if [ -L "$R/home/.cache/art/arm" ]; then
	ZERO=$(find -L "$R/home/.cache/art/arm" -type f -size 0c 2>/dev/null | head -1)
	if [ -n "$ZERO" ]; then
		o "USB ART cache holds 0-byte files ($ZERO) — refusing to start; move the app back to internal storage"
		toast "ATL WebOS: $(title) needs moving back to internal storage — open ATL WebOS"
		exit 1
	fi
fi
# install-time preparation: the manager compiled this app's code at install (run/home/.cache/art/arm/.atl-prep names
# the runtime). After a manager update those files belong to another runtime: drop them, ART compiles again now.
C=$R/home/.cache/art/arm
if [ -f "$C/.atl-prep" ]; then
	B=$M/rt/atl/lib/java/dex/art/oat/arm
	# stat, not wc -c: busybox wc reads the whole file (boot.oat is 19 MB), 0.39 s of every start on a 1.2 GB TV
	NOW="$(cat "$M/rt/IMAGE" 2>/dev/null) $(stat -c %s "$B/boot.art" 2>/dev/null) $(stat -c %s "$B/boot.oat" 2>/dev/null)"
	if [ "$(cat "$C/.atl-prep" 2>/dev/null)" != "$NOW" ]; then
		o "prepared ART cache is for another runtime: removed, ART compiles again"
		rm -f "$C"/* "$C/.atl-prep" 2>/dev/null
	fi
fi
# the install also unpacked the native libraries (run/private/data/app.apk_/.atl-libs, before the move into
# run/private: run/data/app.apk_/.atl-libs; app.apk's size and mtime, the number of libraries). While app.apk is that file and the libraries are there, ATL skips its walk through the APK.
SKIPLIB=
LB=$P/data/app.apk_
if [ -f "$LB/.atl-libs" ] && [ ! -L "$D/app.apk" ]; then
	read -r LS LT LN < "$LB/.atl-libs"
	HAVE=$(ls "$LB/lib" 2>/dev/null | grep -v '\.atl-tmp$' | wc -l)
	if [ "$LS $LT" = "$(stat -c '%s %Y' "$D/app.apk" 2>/dev/null)" ] && [ "${LN:-x}" -le "$HAVE" ] 2>/dev/null; then
		SKIPLIB=1
		o "native libraries: unpacked at install ($LN), ATL does not look through the APK"
	else
		o "native libraries: the install's list does not match (app.apk or lib/ changed); ATL looks through the APK"
	fi
fi
# room to start: ATL writes caches, logs and app data from its first second; a full flash fails the start half way
FREE=$(df -k "$R" 2>/dev/null | awk 'NR==2 {print int($4/1024)}')
if [ -n "$FREE" ] && [ "$FREE" -lt 8 ]; then
	o "only $FREE MB free on the app storage: not starting"
	toast "ATL WebOS: not enough free space to start $(title) ($FREE MB free) - remove an app in ATL WebOS"
	exit 1
fi
# settings: run/settings.conf (written by the manager's page) over the defaults in apk.conf
cv() { v=$(sed -n "s/^$1=//p" "$R/settings.conf" 2>/dev/null | head -1); [ -n "$v" ] || v=$(sed -n "s/^$1=//p" "$D/apk.conf" 2>/dev/null | head -1); echo "$v"; }
DP=$(cv DPAD); [ -n "$DP" ] || DP=keys; [ "$DP" = mouse ] && DP=
SC=$(cv SOFTCURSOR)
HW=$(cv HWDEC)
# An app's views draw through Skia (libatlskia.so) on the GPU unless its settings say otherwise: SKIA=0 for GTK's own
# drawing. SKIA=1 (Skia on the CPU, from before the two Skia choices were merged) draws as the default now. GTK's
# renderer asks the driver for a fresh full-screen texture about every frame while an app redraws (a 1.2 GB TV,
# scrolling a React Native app: 88.4 MB/s of GPU memory, and the app closed for low memory within 16-25 s); Skia
# draws a window whole into one surface it reuses (5.4 MB/s on the same path, and it ran for over six minutes).
# On a TV whose GTK does not render with GL, ATL_SKIA_GPU falls back to Skia on the CPU.
SKIAENV="ATL_SKIA=1 ATL_SKIA_GPU=1"
if [ "$(cv SKIA)" = 0 ]; then SKIAENV=; fi
mkdir -p /tmp/xdg 2>/dev/null
S=/tmp/xdg/wayland-$(echo "$ID" | tr . -)
# hardware video (HWDEC=0 in the app's settings: software decoding): atlvdec = this app's bin/run, socket V; the
# window is exported (XDGSHIM_EXPORT) so the helper can place the video plane under it and xdgshim cuts the hole
V=/tmp/xdg/atlvdec-$(echo "$ID" | tr . -)
VDEC=
if [ "$HW" != 0 ] && [ -x "$D/bin/run" ] && [ -f "$D/bin/run.sh" ] && [ "$(head -c 4 "$D/bin/run")" = "$(printf '\177ELF')" ]; then
	rm -f "$V.winid" "$V.winid.region"
	# what the TV's decoder takes (codecs, sizes, HDR/Dolby Vision/DTS flags): the helper writes it at every start,
	# keeping the TV's flags from the last start on the same firmware; ATL advertises from it (AtlHwCaps)
	env $XENV APPID=$ID SDL_WEBOS_ACCESS_POLICY_KEYS_BACK=true ATLVDEC_SDL=1 ATLVDEC_WINID_FILE="$V.winid" ATLVDEC_CAPS="$R/hwcaps.json" \
		"$D/bin/run" "$V" 2>> "$R/vdec.log" &
	VDEC=$!
	o "hardware video helper pid $VDEC"
	HWENV="ATL_HWDEC=1 ATL_HWDEC_SOCK=$V ATL_HWDEC_CAPS=$R/hwcaps.json"
	SHENV="XDGSHIM_EXPORT=$V.winid XDGSHIM_NOOPAQUE=1"
	if grep -q '^video-hole=clear' "$M/rt/atl/FEATURES" 2>/dev/null; then SHENV="$SHENV XDGSHIM_HOLE=clear"; fi
else
	HWENV=; SHENV=
	o "hardware video off"
fi
# WebViews on the TV's own web engine (LG's libcbe.so, the Chromium webOS runs its web apps on): the app's bin/run
# with libatlcbe.so next to it is the engine helper, started by ATL at the first WebView (android.webkit.CbeEngine);
# its window joins the surface group xdgshim makes this window own. Every WebView of every app uses it.
CBEENV=
cbetrim
if [ -f /usr/lib/libcbe.so ] && [ -f "$D/bin/libatlcbe.so" ] && \
   [ "$(head -c 4 "$D/bin/run")" = "$(printf '\177ELF')" ]; then
	mkdir -p "$R/cbe" || exit 1
	if [ ! -d "$R/cbe/user-data" ]; then
		(umask 077; mkdir "$R/cbe/user-data") || exit 1
	fi
	CBEENV="ATL_WEBVIEW_ENGINE=lg ATL_CBE_EXE=$D/bin/run ATL_CBE_DATA=$R/cbe ATL_CBE_GROUP=$ID ATL_CBE_LDPATH=/mnt/bsppart/bsp/lib:/mnt/bsppart/bsp/usr/lib:/mnt/license/usr/lib"
	# the engine shows its window only once this ATL window is on screen (xdgshim writes the file then)
	CBEENV="$CBEENV ATLCBE_SHOWN=$R/cbe/owner.shown"
	SHENV="$SHENV XDGSHIM_GROUP=$ID XDGSHIM_SHOWN=$R/cbe/owner.shown"
	o "WebView engine: the TV's (LG)"
fi
# extractNativeLibs="false" (apk.conf LIBS_IN_APK=lib/<abi>/): Android loads the libraries from the APK and dladdr
# names them "<apk>!/lib/<abi>/<name>"; bionic's dladdr does the same for the unpacked ones (runtime 0.2.141+)
LIBENV=
LA=$(sed -n 's/^LIBS_IN_APK=//p' "$D/apk.conf" 2>/dev/null | head -1)
[ -n "$LA" ] && LIBENV="ATL_NATIVE_LIB_DIR=$P/data/app.apk_/lib ATL_NATIVE_LIB_APK=$D/app.apk!/$LA"
# the start splash (runtime compat17+, ATL zzz93533): LG's launch picture stays in the window until the app has
# drawn its content (LG removes its own at the window's first frame, often seconds before the app draws)
SPENV=
[ -f "$D/splash.png" ] && SPENV="ATL_START_SPLASH=$D/splash.png"
# XDGSHIM_TI: run/ti.in takes phone typing and test keys ("k <evdev code> <1|0>": no LG input, the screen can stay off)
env $XENV XDG_RUNTIME_DIR=/tmp/xdg XDGSHIM_APPID=$ID XDGSHIM_TI="$R/ti" $SHENV ${DP:+XDGSHIM_DPAD=$DP} ${SC:+XDGSHIM_SOFTCURSOR=$SC} "$M/bin/xdgshim" -1 "$S" 2>> "$R/shim.log" &
SHIM=$!
# the bridge makes its socket at once, but on a TV short of memory (apps in swap) its start can take more than the
# 4 s this waited (the manager failed that way), and the app then started without a display: up to 20 s while it runs
i=0; while [ ! -S "$S" ] && [ $i -lt 1000 ] && kill -0 $SHIM 2>/dev/null; do sleep 0.02; i=$((i+1)); done
o "wayland socket $( [ -S "$S" ] && echo ok || echo missing) after $i polls"
# the manager's General settings (run/general.conf) first: the app's own ENV_ lines, later, win
EXTRA=$( (sed -n 's/^ENV_//p' "$M/run/general.conf" 2>/dev/null; sed -n 's/^ENV_//p' "$D/apk.conf"; sed -n 's/^ENV_//p' "$R/settings.conf" 2>/dev/null) | tr '\n' ' ')
# atlfix32.so is optional. If the TV's loader can't load a preload (e.g. a symbol version is missing),
# the process dies at exec, so test it with /bin/true first and leave it out if it fails.
PRELOAD=
if [ -f "$M/bin/atlfix32.so" ] && LD_PRELOAD="$M/bin/atlfix32.so" /bin/true 2>/dev/null; then
	PRELOAD="$M/bin/atlfix32.so"
else
	o "atlfix32.so does not load under this TV's loader; starting without the preload (LG PulseAudio fix + crash backtrace off)"
fi
# sound goes to the TV's PulseAudio; without its socket ALSA's default falls back to a hardware device that takes the
# audio without playing it (no sound, an underrun at every write). Where the socket is differs between webOS versions.
PS=
for ps_s in /var/run/pulse/native /run/pulse/native /tmp/pulse/native /var/run/pulse-system/native /tmp/pulseaudio/native \
	/var/run/user/*/pulse/native /run/user/*/pulse/native; do
	[ -S "$ps_s" ] && { PS=$ps_s; break; }
done
if [ -n "$PS" ]; then
	o "sound: PulseAudio at $PS"
else
	o "sound: no PulseAudio socket found ($(ls -d /var/run/pulse* /run/pulse* /tmp/pulse* /var/run/user/*/pulse* 2>/dev/null | tr '\n' ' ')); ALSA plays on the hardware device"
	PS=/var/run/pulse/native
fi
# the GPU through the Wayland window (Mali TVs, see AppRun): off for this app after it ended within a minute on it
GPUENV=ATL_GPU_WL=1
[ -f "$R/gpu-off" ] && GPUENV=ATL_GPU_WL=0
# ATL accepts multiple APKs. Keep app.apk first for data and native libraries.
RESAPK=
if grep -qx 'DENSITY_SPLIT=1' "$D/apk.conf"; then
    RESAPK="$D/density.apk"
fi
# Match xdgshim's initial TV surface before the first layout. Leanback apps
# such as Anilife can position startup dialogs before GTK's first resize.
TVSIZE=
if grep -qx 'LEANBACK=1' "$D/apk.conf"; then
    export ATL_FORCE_FULLSCREEN=1 ATL_DISABLE_WINDOW_DECORATIONS=1
    TVSIZE="-w 1920 -h 1080"
fi
GT0=$(up)
env $XENV XDG_RUNTIME_DIR=/tmp/xdg WAYLAND_DISPLAY="$S" HOME="$P/home" ANDROID_APP_DATA_DIR="$P/data" $GPUENV \
	GSK_RENDERER=cairo PULSE_SERVER=unix:$PS \
	SHARUN_ALLOW_LD_PRELOAD=1 LD_PRELOAD="$PRELOAD" \
	ATL_INPUT_FIFO="$R/ti.in" ATL_IS_TELEVISION=1 ATL_DENSITY=320 WEBOSATL_RUNTIME="$M/rt" ${SKIPLIB:+ATL_SKIP_NATIVES_EXTRACTION=1} \
	GIO_EXTRA_MODULES= $HWENV $SKIAENV $CBEENV $SPENV $LIBENV $EXTRA \
	sh "$M/rt/AppRun" $TVSIZE "$D/app.apk" ${RESAPK:+"$RESAPK"} >> "$R/app.log" 2>&1 &
ATL=$!
o "ATL pid $ATL (kernel $(uname -r))"
# extra logging: where the app stands 20 s after its start (AppRun execs the loader, so $ATL is the app). An app that
# never writes to app.log and never shows a window (webOS 3.9, issue 19) is then caught in the act: its state, the
# kernel call each thread waits in (first number of syscall), sandbox flags, and what app.log holds by then.
if [ "$XL" = true ]; then
	( sleep 20
	  kill -0 $ATL 2>/dev/null || exit 0
	  {
		echo "$(up) app at 20 s: app.log $(wc -c < "$R/app.log" 2>/dev/null) bytes"
		grep -E '^(Name|State|Threads|VmRSS|Seccomp|NoNewPrivs|CapEff):' /proc/$ATL/status 2>&1 | tr '\n\t' '  '; echo
		for t in /proc/$ATL/task/*; do
			echo "  thread ${t##*/} $(cat $t/comm 2>/dev/null) wchan=$(cat $t/wchan 2>/dev/null) syscall=$(cut -d' ' -f1 $t/syscall 2>/dev/null)"
		done | head -40
		echo "  exe $(readlink /proc/$ATL/exe 2>/dev/null); maps: $(grep -c . /proc/$ATL/maps 2>/dev/null) lines, $(grep -o '[^/ ]*\.so[.0-9]*$' /proc/$ATL/maps 2>/dev/null | sort -u | wc -l) libraries"
	  } >> "$L" 2>&1 ) < /dev/null > /dev/null 2>&1 &
fi
# logs stay bounded while the app runs: above LIM (512 KB, 2 MB with extra logging) the last LIM go to <log>.1 and
# the log is emptied in place (the writers append, so they go on at its start)
trim() { for f in "$R/app.log" "$R/shim.log" "$R/vdec.log"; do
	[ -f "$f" ] && [ "$(wc -c < "$f")" -gt "${LIM:-524288}" ] && tail -c "${LIM:-524288}" "$f" > "$f.1" && : > "$f"
done; }
( while sleep 60; do trim; cbetrim; done ) < /dev/null > /dev/null 2>&1 &
TRIM=$!
# the helper must not outlive the app: one stuck in NDL holds the TV's only video decoder
vstop() { [ -n "$VDEC" ] || return; kill $VDEC 2>/dev/null; i=0; while kill -0 $VDEC 2>/dev/null && [ $i -lt 30 ]; do sleep 0.2; i=$((i+1)); done; kill -9 $VDEC 2>/dev/null; rm -f "$V" "$V.winid" "$V.winid.region"; }
stop() { o "$1"; rec "{\"ev\": \"end\", \"t\": $(date +%s), \"up\": $(up), \"how\": \"closed (stopped by webOS: $1)\"}"; kill $TRIM 2>/dev/null; kill $ATL 2>/dev/null; sleep 1; kill -9 $ATL 2>/dev/null; kill $SHIM 2>/dev/null; vstop; exit 0; }
trap 'stop TERM' TERM
trap 'stop INT' INT
trap 'stop HUP' HUP
wait $SHIM
o "shim exited rc=$?"
if kill -0 $ATL 2>/dev/null; then
	rec "{\"ev\": \"end\", \"t\": $(date +%s), \"up\": $(up), \"how\": \"the window helper (xdgshim) ended first\"}"
	BADEND=1
	kill $ATL 2>/dev/null
	wait $ATL 2>/dev/null
	o "ATL exited rc=$?"
else
	wait $ATL 2>/dev/null
	RC=$?
	[ $RC -ne 0 ] && BADEND=1
	o "ATL exited rc=$RC"
	rec "{\"ev\": \"end\", \"t\": $(date +%s), \"up\": $(up), \"rc\": $RC}"
fi
kill $TRIM 2>/dev/null
vstop
# ATL closed the app itself because the TV was about to run out of memory (ATLMemoryGuard): webOS would have restarted
# the whole TV. Say so, the app just disappeared otherwise
if tail -n 200 "$R/app.log" 2>/dev/null | grep -a -q "ATLMemory: closing the app"; then
	o "closed by ATL: the TV was out of memory"
	toast "ATL WebOS: $(title) was closed because the TV ran out of memory. Closing other apps leaves it more room."
fi
# the web engine's automatic window test (webOS 11.2 hides the app when the page's window joins it; native/atlcbe
# autotry): the helper wrote "shown <n> <uptime> <name>" to run/cbe/autotry.txt. Hidden by webOS within 8 s of that
# -> "result <n> hidden" and the app starts again with the next setting (up to 8 times per open); on screen for
# 15 s -> "result <n> ok", which the helper keeps from then on
AT=$R/cbe/autotry.txt
if [ -f "$AT" ]; then
	LS=$(grep '^shown ' "$AT" | tail -n 1)
	TI=$(echo "$LS" | cut -d' ' -f2); TT=$(echo "$LS" | cut -d' ' -f3); TN=$(echo "$LS" | cut -d' ' -f4-)
	if [ -n "$TI" ] && ! grep -q "^result $TI " "$AT"; then
		MIN=$(awk -v t="$TT" '/ window minimized/ { if ($2 + 0 >= t - 1 && $2 + 0 <= t + 8) { print $2; exit } }' "$R/shim.log" 2>/dev/null)
		if [ -n "$MIN" ]; then
			echo "result $TI hidden" >> "$AT"
			o "web engine window test: setting $TI ($TN) hidden by webOS after $(awk -v a="$TT" -v b="$MIN" 'BEGIN { printf "%.1f", b - a }') s"
			if [ "${ATL_AUTOTRY_N:-0}" -lt 8 ]; then
				ATL_AUTOTRY_N=$((${ATL_AUTOTRY_N:-0} + 1)); export ATL_AUTOTRY_N
				o "web engine window test: starting again with the next setting"
				exec sh "$0" "$@"
			fi
		elif awk -v a="$TT" -v b="$(up)" 'BEGIN { exit !(b - a >= 15) }'; then
			echo "result $TI ok" >> "$AT"
			o "web engine window test: setting $TI ($TN) stayed on screen: kept for this app"
		fi
	fi
fi
# a crash or failure within a minute on the GPU: the next start draws on the CPU (run/gpu-off; Reinstall or adding
# the app again clears it). The Wayland-window GPU path (Mali), or any GPU start where GTK lost the display at its
# first GL flush (LG C1, webOS 6.5.3: "Error flushing display: Invalid argument"). Not when the app's own code failed:
# a missing ATL native (UnsatisfiedLinkError) or a JNI abort ends the app on the CPU too (issue #17)
if [ -n "${BADEND:-}" ] && [ ! -f "$R/gpu-off" ] && grep -a -q -E "GPU through the Wayland window|Error flushing display" "$R/app.log" 2>/dev/null &&
   ! grep -a -q -E "ATL: root cause .*UnsatisfiedLinkError|JNI DETECTED ERROR|Failed anonymous mmap|heap.cc:[0-9]+\] Check failed" "$R/app.log" 2>/dev/null &&
   awk -v a="$GT0" -v b="$(up)" 'BEGIN { exit !(b - a < 60) }'; then
	: > "$R/gpu-off"
	o "ended within a minute on the GPU: GPU off for this app, starting it again on the CPU"
	toast "ATL WebOS: $(title) could not draw with the TV's GPU. Starting it again without the GPU."
	exec sh "$0" "$@"
fi
"""


def _ti(name, mode, size=0, kind=tarfile.REGTYPE, uid=0, gid=0):
    ti = tarfile.TarInfo(name)
    ti.type, ti.mode, ti.size = kind, mode, size
    ti.uid, ti.gid = uid, gid
    # no name exists for an app uid (app users are not in /etc/passwd): an empty name makes a name-based
    # extractor fall back to the numeric uid instead of resolving "root" to 0
    ti.uname = ti.gname = "" if uid else "root"
    ti.mtime = int(time.time())
    return ti


def build_ipk(appid, title, apk_path, icon_png, pkg, leanback, out_path, splash_png=None, gl=None, resources=None):
    base = "./usr/palm/applications/" + appid
    appinfo = {"id": appid, "version": "1.0.%d" % (int(time.time()) % 60000), "vendor": "ATL WebOS (no root)",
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
    files = [("appinfo.json", json.dumps(appinfo, indent=1).encode(), 0o644),
             ("apk.conf", conf.encode(), 0o644),
             ("icon.png", icon_png, 0o644),
             ("bin/run.sh", RUN_SH.replace("@MANAGER@", MANAGER_ID).encode(), 0o755)]
    if resources:
        files.append(("density.apk", resources, 0o644))
    # rule 5: every app gets LG's signed jail files (next to appinfo.json, mode 0644), whether or not
    # it is on USB now, so a later move needs no reinstall. Without a verified pair the app is still
    # built — it just cannot use USB storage until the files are available.
    _jail = jail_files()
    if _jail[0]:
        files.append(("jail_app.conf", open(_jail[0], "rb").read(), 0o644))
        files.append(("jail_app.conf.sig", open(_jail[1], "rb").read(), 0o644))
    else:
        log("build_ipk: no verified jail files (%s) — built without them, USB move stays off" % _jail[1])
    vdec = os.path.join(D, "bin", "atlvdec")
    if os.path.isfile(vdec):  # bin/run = the hardware video helper (a copy: the luna role names the real exe)
        files.append(("bin/run", open(vdec, "rb").read(), 0o755))
        cbe = os.path.join(D, "bin", "libatlcbe.so")
        if os.path.isfile(cbe):  # the web engine helper bin/run loads for --atlcbe (WebViews on the TV's engine)
            files.append(("bin/libatlcbe.so", open(cbe, "rb").read(), 0o644))
    else:  # an older manager without atlvdec: the script is bin/run, software video
        files.append(("bin/run", RUN_SH.replace("@MANAGER@", MANAGER_ID).encode(), 0o755))
    if splash_png:
        files.append(("splash.png", splash_png, 0o644))
    data = io.BytesIO()
    size = 0
    # the app folder is 0777 and owned by the manager's uid, so the manager can rename app.apk in it
    # later whatever ownership the installer applies (some create it root-owned 0755)
    mgr_uid, mgr_gid = os.getuid(), os.getgid()
    # plain USTAR, no PAX headers: webOS 3's installer drops the files of paths over 100 characters that PAX
    # names (issue 19: the bin/py3 modules); USTAR stores them as prefix + name, up to 255
    with tarfile.open(fileobj=data, mode="w:gz", format=tarfile.USTAR_FORMAT, compresslevel=1) as tf:
        for dname in ("./usr", "./usr/palm", "./usr/palm/applications"):
            tf.addfile(_ti(dname, 0o755, kind=tarfile.DIRTYPE))
        # bin/ 0777 as run/: the installer makes the app's files root's, and the manager replaces bin/run (the video
        # helper) there when it updates (upgrade_app_helpers); with 0755 apps it installed never got a new helper
        tf.addfile(_ti(base + "/bin", 0o777, kind=tarfile.DIRTYPE))
        tf.addfile(_ti(base, 0o777, kind=tarfile.DIRTYPE, uid=mgr_uid, gid=mgr_gid))
        tf.addfile(_ti(base + "/run", 0o777, kind=tarfile.DIRTYPE))
        for name, b, mode in files:
            tf.addfile(_ti(base + "/" + name, mode, len(b)), io.BytesIO(b))
            size += len(b)
        st = os.stat(apk_path)
        with open(apk_path, "rb") as f:
            tf.addfile(_ti(base + "/app.apk", 0o644, st.st_size), f)
        size += st.st_size
    control = ("Package: %s\nVersion: %s\nSection: misc\nPriority: optional\nArchitecture: arm\nInstalled-Size: %d\n"
               "Maintainer: ATL WebOS\nDescription: %s (ATL WebOS, no root)\nwebOS-Package-Format-Version: 2\n"
               "webOS-Packager-Version: x.y.x\n" % (appid, appinfo["version"], size // 1024, title)).encode()
    ctl = io.BytesIO()
    with tarfile.open(fileobj=ctl, mode="w:gz", format=tarfile.USTAR_FORMAT) as tf:
        tf.addfile(_ti("./control", 0o644, len(control)), io.BytesIO(control))

    def member(name, b):
        h = ("%-16s%-12d%-6d%-6d%-8s%-10d`\n" % (name, int(time.time()), 0, 0, "100644", len(b))).encode()
        return h + b + (b"\n" if len(b) % 2 else b"")

    with open(out_path, "wb") as f:
        f.write(b"!<arch>\n" + member("debian-binary", b"2.0\n") + member("control.tar.gz", ctl.getvalue()))
        f.write(member("data.tar.gz", data.getvalue()))
    return appinfo["version"]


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
_scan_cache = {}


def _log_text(path):
    """a log's text (cached by size and time); "" when missing"""
    try:
        st = os.stat(path)
    except OSError:
        return ""
    key = (st.st_size, st.st_mtime)
    c = _scan_cache.get(path)
    if c and c[0] == key:
        return c[1]
    try:
        with open(path, "rb") as f:
            t = f.read().decode("utf-8", "replace")
    except OSError:
        t = ""
    _scan_cache[path] = (key, t)
    return t


def _app_runs(appid):
    """the app's runs, newest first: (time, app.log text, vdec.log text); a run's trimmed earlier part included"""
    r = os.path.join(APPS, appid, "run")
    out = []
    for suf in ("", ".run1", ".run2"):
        a = _log_text(os.path.join(r, "app.log" + suf))
        if not suf:
            a = _log_text(os.path.join(r, "app.log.1")) + a
        v = _log_text(os.path.join(r, "vdec.log" + suf)) if suf else _log_text(os.path.join(r, "vdec.log.1")) + _log_text(os.path.join(r, "vdec.log"))
        try:
            t = max(os.path.getmtime(os.path.join(r, n + suf)) for n in ("app.log", "nr.log") if os.path.exists(os.path.join(r, n + suf)))
        except ValueError:
            continue
        if a or v:
            out.append((t, a, v))
    return out


def _video_outcome(v):
    """the last video session in a vdec.log: (state, codec, details) or None when the app played no video"""
    sess = re.split(r"\] atlvdec: OPEN codec=", v)
    if len(sess) < 2:
        return None
    last = sess[-1]
    codec = last.split(" ", 1)[0]
    if "first frame presented" in last:
        return "ok", codec, "shown by the TV's decoder (Starfish)"
    m = re.search(r"NDL_DirectMediaUnload\(\) = \d+ \(fed (\d+), failed (\d+)\)", last)
    if m and int(m.group(1)) > 0 and int(m.group(2)) * 10 < int(m.group(1)):
        return "ok", codec, "shown by the TV's decoder (NDL)"
    for pat in (r"NDL refused: ([^\n]*)", r"NDL unavailable: ([^\n]*)", r"Starfish failed: ([^\n]*)",
                r"(\S+ needs the Starfish pipeline); refused"):
        m = re.search(pat, last)
        if m:
            return "bad", codec, m.group(1)[:80]
    return None  # opened, but nothing shown yet (closed at once): says nothing


def tv_status():
    """the six lights: [(state, label, detail)] and the summary line"""
    apps = []
    ids = sorted(d for d in os.listdir(APPS) if d.startswith(PREFIX) and os.path.isdir(os.path.join(APPS, d, "run")))
    for appid in ids:
        try:
            title = json.load(open(os.path.join(APPS, appid, "appinfo.json"))).get("title", appid)
        except (OSError, ValueError):
            title = appid
        for t, a, v in _app_runs(appid):
            apps.append((t, title, appid, a, v))
    apps.sort(key=lambda x: -x[0])  # newest run first
    when = lambda t: time.strftime("%d %b %H:%M", time.localtime(t))

    # 1. the screen on the GPU: the probe drew a red pixel and read it back; apps the manager moved off the GPU
    g = gpu_check()
    dec = g.get("decision", "")
    px = g.get("pixel") or (g.get("wl_pixel") if g.get("wl_result") == "ok" else None)
    off = [x[1] for x in {(y[2], y[1]) for y in apps} if os.path.exists(os.path.join(APPS, x[0], "run", "gpu-off"))]
    # a driver with no display without a window (Mali): the newest app start's own window check decides
    app_gl = next(((t, title, m.group(0)) for t, title, appid, a, v in apps
                   for m in [re.search(r"AppRun: TV GL driver [^\n]*", a)] if m), None)
    # AppRun decides without a window only for a driver whose check passed on a display of its own (surfaceless): one
    # with only its default display (Mali-G510, webOS 11.2) draws the test pixel there too, but apps still go by
    # their window check, and the manager's own probe (no window) always ends in ATL_GL=sw
    own_display = g.get("result") == "ok" and g.get("platform") not in (None, "", "default")
    needs_window = g.get("egl_load") == "ok" and not own_display and "wl_result" not in g
    if needs_window:
        if not app_gl:
            gpu = ("none", "Screen on GPU", "not tested yet: open an app")
        elif "GPU through the Wayland window (" in app_gl[2]:
            if off:
                gpu = ("warn", "Screen on GPU", "works; off for %s (it failed on the GPU)" % ", ".join(off[:2]))
            else:
                gpu = ("ok", "Screen on GPU", "%s drew on the GPU through its window (%s)" % (app_gl[1], when(app_gl[0])))
        else:
            gpu = ("bad", "Screen on GPU", "%s: the GPU window check failed, apps draw on the CPU (%s)" % (app_gl[1], when(app_gl[0])))
    elif "ATL_GL=sw" in dec or g.get("result") not in ("ok", "skipped", None) and g.get("wl_result") != "ok":
        gpu = ("bad", "Screen on GPU", "the GPU driver failed its check (%s): apps draw on the CPU" % (g.get("wl_result") or g.get("result")))
    elif not px:
        gpu = ("none", "Screen on GPU", "not tested yet")
    elif px.lower() != "ff0000ff":
        gpu = ("bad", "Screen on GPU", "the GPU drew a wrong colour (%s)" % px)
    elif "GSK=cairo" in dec:
        gpu = ("warn", "Screen on GPU", "the GPU draws, but its OpenGL ES is too old for GTK: screens drawn on the CPU")
    elif off:
        gpu = ("warn", "Screen on GPU", "works; off for %s (it failed on the GPU)" % ", ".join(off[:2]))
    else:
        gpu = ("ok", "Screen on GPU", "a test frame was drawn and read back")

    # 2.-6. from the apps' own runs, newest first
    skia = video = sound = av = dolby = None
    for t, title, appid, a, v in apps:
        if not skia:
            i, j = a.rfind("atlskia: GPU drawing on"), a.rfind("atlskia: GPU drawing off (")
            if j > i:
                why = a[j + 26:a.find(")", j + 26)]
                skia = ("warn", "Skia on GPU", "%s drew on the CPU: %s (%s)" % (title, why[:60], when(t)))
            elif i >= 0:
                skia = ("ok", "Skia on GPU", "%s drew with Skia on the GPU (%s)" % (title, when(t)))
        vo = _video_outcome(v) if v else None
        if not video and vo:
            video = (vo[0], "HW video", "%s: %s %s (%s)" % (title, vo[1].upper(), vo[2], when(t)))
        if not av and vo and vo[0] == "ok":
            last = v[v.rfind("] atlvdec: OPEN codec="):]
            if "Mode B: loaded with the app's audio" in last:
                av = ("ok", "A/V: new pipeline", "%s: sound and picture in the TV's pipeline, one clock (%s)" % (title, when(t)))
            elif "Mode B:" in last:
                av = ("warn", "A/V: old pipeline", "%s asked for the new pipeline but used the old one (%s)" % (title, when(t)))
            else:
                av = ("warn", "A/V: old pipeline", "%s: sound through PulseAudio next to the video (%s)" % (title, when(t)))
        if not dolby:
            m = re.search(r"Mode B: loaded with the app's audio \((E-AC-3|AC-3)", v)
            if m:
                dolby = ("ok", "Dolby passthrough", "%s: %s went to the TV as it is (%s)" % (title, m.group(1), when(t)))
            elif re.search(r"Mode B: the Load with audio failed \(AC-3", v):
                dolby = ("bad", "Dolby passthrough", "%s: the TV refused AC-3 / E-AC-3 (%s)" % (title, when(t)))
        if not sound:
            m = re.search(r"AudioTrack: [\d.]+ s playing: wrote (\d+) ms", a)
            if (m and int(m.group(1)) > 0) or "Mode B: loaded with the app's audio" in v:
                sound = ("ok", "App sound", "%s played sound (%s)" % (title, when(t)))
    lights = [gpu,
              skia or ("none", "Skia on GPU", "not tested yet: open an app with Drawing set to Skia"),
              video or ("none", "HW video", "not tested yet: play a video in an app"),
              sound or ("none", "App sound", "not tested yet: play sound in an app"),
              av or ("none", "A/V pipeline", "not tested yet: play a video in an app"),
              dolby or ("none", "Dolby passthrough", "not tried yet: needs a Dolby (AC-3) video with the new A/V pipeline")]
    n = sum(1 for x in lights if x[0] == "ok")
    tested = sum(1 for x in lights if x[0] != "none")
    gname = (g.get("wl_gl_renderer") or g.get("gl_renderer") or "").split(",")[0].strip()
    if not gname and app_gl:
        m = re.search(r"GPU through the Wayland window \(([^,)]+)", app_gl[2])
        gname = m.group(1).strip() if m else ""
    try:
        o = json.load(open("/var/run/nyx/os_info.json"))
        wv = "webOS " + o.get("webos_release", "?")
    except (OSError, ValueError):
        wv = ""
    line = " \u00b7 ".join(x for x in ("%d of %d work" % (n, tested) if tested else "nothing tested yet",
                                       "checked " + time.strftime("%H:%M"), gname, wv) if x)
    return lights, line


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
        if not os.path.isfile(os.path.join(APPS, appid, "app.apk")) or not os.path.isdir(inbox):
            return False, "Connect USB and enable updates in ATL USB Storage first"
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


def install_apk(apk_path, src, resources=None):
    """APK file -> webOS app; returns (ok, message)"""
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
    title = (info.get("label") or pkg).strip()[:40]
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
    if helper_moved(appid):
        return queue_usb_apk(appid, apk_path, resources)
    full = room_for(apk_path, len(resources) if resources else 0)
    if full:
        status("%s: %s" % (title, full))
        return False, full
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
                            poll=lambda: app_version(appid) == ver)
    finally:
        try:
            os.remove(ipk)
        except OSError:
            pass
    log("dev/install", appid, out.replace("\n", " ")[-600:])
    ok = app_version(appid) == ver or re.search(r'"state"\s*:\s*"installed"', out) is not None
    if ok:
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
                        timeout=180, poll=lambda: not os.path.isdir(os.path.join(APPS, appid)))
    log("dev/remove", appid, out.replace("\n", " ")[-400:])
    for _ in range(20):
        if not os.path.isdir(os.path.join(APPS, appid)):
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
            _remove_tree(p)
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
                mb = round(_tree_stats(os.path.join(APPS, d))[1] / 1048576.0, 1)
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
                        mb = round(_tree_stats(p)[1] / 1048576.0, 1)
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
                    mb = round(_tree_stats(p)[1] / 1048576.0, 1)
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
            _remove_tree(p)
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
            ok, msg = install_apk(out, name, resources)
            if ok:
                picked = ", ".join(rep.get("picked") or []) or "armeabi-v7a"
                msg = "%s (bundle: base + %s)" % (msg, picked)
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
    return install_apk(path, name)


def _apk_abis(path):
    """the ABIs an APK ships native libraries for (lib/<abi>/*.so), empty for an APK without native code"""
    import zipfile
    try:
        with zipfile.ZipFile(path) as z:
            return {n.split("/")[1] for n in z.namelist() if n.startswith("lib/") and n.endswith(".so") and n.count("/") >= 2}
    except (OSError, zipfile.BadZipFile):
        return set()


def from_url(url):
    if not re.match(r"^https?://", url or ""):
        return False, "need an http(s) URL"
    os.makedirs(WORK, exist_ok=True)
    tmp = os.path.join(WORK, "dl.apk")
    status("downloading %s" % url[:80])
    req = urllib.request.Request(url, headers={"User-Agent": "webosatl-nr/1"})
    n = 0
    with urllib.request.urlopen(req, timeout=60) as r, open(tmp, "wb") as f:
        while True:
            b = r.read(1 << 16)
            if not b:
                break
            n += len(b)
            if n > MAX_APK:
                raise RuntimeError("file too big")
            f.write(b)
    try:
        return _install_file(tmp, url.rsplit("/", 1)[-1][:60])
    finally:
        try:
            os.remove(tmp)
        except OSError:
            pass


def from_upload(path, name):
    try:
        return _install_file(path, name)
    finally:
        try:
            os.remove(path)
        except OSError:
            pass


# ------------------------------------------------------------------ web
CSS = """
:root{--bg:#0b0f14;--card:#151b23;--card2:#1c2430;--line:#263142;--fg:#e8eaf0;--mut:#93a0b4;--acc:#3ddc84;--acc2:#2bb86b;--bad:#ff7a7a}
*{box-sizing:border-box}body{margin:0;font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;background:radial-gradient(circle at 50% -20%,#1b2633,var(--bg) 60%);color:var(--fg);min-height:100vh}
.wrap{max-width:860px;margin:0 auto;padding:20px 16px 60px}
header{display:flex;align-items:center;gap:14px;margin:6px 0 18px}header img{width:52px;height:52px;border-radius:14px}
h1{font-size:22px;margin:0}header small{color:var(--mut)}
.card{background:var(--card);border:1px solid var(--line);border-radius:18px;padding:18px;margin:14px 0}
.card h2{font-size:16px;margin:0 0 12px;color:var(--mut);font-weight:600;letter-spacing:.3px;text-transform:uppercase}
.drop{border:2px dashed var(--line);border-radius:14px;padding:26px;text-align:center;cursor:pointer;transition:.2s}
.drop.on,.drop:hover{border-color:var(--acc);background:#13241b}.drop b{font-size:17px}.drop small{display:block;color:var(--mut);margin-top:6px}
.or{display:flex;align-items:center;gap:10px;color:var(--mut);margin:14px 0}.or:before,.or:after{content:"";flex:1;height:1px;background:var(--line)}
.urlrow{display:flex;gap:8px}input[type=text]{flex:1;min-width:0;font-size:16px;padding:12px 14px;border-radius:12px;border:1px solid var(--line);background:var(--card2);color:var(--fg)}
button{font-size:15px;padding:11px 16px;border-radius:12px;border:0;font-weight:700;cursor:pointer;background:var(--acc);color:#05200f}
button.ghost{background:var(--card2);color:var(--fg);border:1px solid var(--line)}button.bad{background:#3a1b20;color:var(--bad)}
button:disabled{opacity:.5;cursor:default}
.prog{display:none;margin-top:14px;background:var(--card2);border-radius:12px;padding:12px 14px}.prog.on{display:block}
.bar{height:6px;border-radius:3px;background:var(--line);overflow:hidden;margin-top:8px}.bar i{display:block;height:100%;width:40%;background:var(--acc);animation:mv 1.2s infinite ease-in-out}
@keyframes mv{0%{margin-left:-40%}100%{margin-left:100%}}
.msg{margin-top:10px;font-size:14px}.msg.ok{color:var(--acc)}.msg.err{color:var(--bad)}
.app{padding:14px 0;border-top:1px solid var(--line)}.app:first-of-type{border-top:0}
.app img{width:64px;height:64px;border-radius:14px;background:var(--card2)}.app .t{font-weight:700;font-size:17px}.app .p{color:var(--mut);font-size:13px;word-break:break-all}
.opts{display:flex;flex-wrap:wrap;gap:8px;margin-top:10px;align-items:center}
.seg{display:inline-flex;background:var(--card2);border:1px solid var(--line);border-radius:10px;overflow:hidden}
.seg button{background:none;color:var(--mut);border-radius:0;padding:8px 12px;font-weight:600}.seg button.sel{background:var(--acc);color:#05200f}
.empty{color:var(--mut);text-align:center;padding:18px}.log{font-family:ui-monospace,monospace;font-size:12.5px;color:var(--mut);white-space:pre-wrap;overflow-wrap:anywhere;word-break:break-word}
.card{min-width:0;overflow:hidden}
.head{display:flex;align-items:center;gap:12px;cursor:pointer;user-select:none}.head .txt{flex:1;min-width:0}
.chev{width:34px;height:34px;border-radius:10px;display:flex;align-items:center;justify-content:center;background:var(--card2);border:1px solid var(--line);transition:transform .2s}
.app.open .chev,.gen.open .chev{transform:rotate(180deg)}.gen.open .more{display:block}#gmsg:empty{display:none}.more{display:none;margin-top:12px;padding:12px;border-radius:12px;background:var(--card2)}.app.open .more{display:block}
.row2{display:grid;grid-template-columns:104px 1fr;align-items:center;gap:10px;margin:8px 0}.lbl{font-size:14px;color:var(--fg)}
.drive{border:1px solid var(--line);border-radius:12px;padding:12px 14px;margin:10px 0;background:var(--card2);min-width:0}
.drive-top{display:flex;flex-wrap:wrap;align-items:center;justify-content:space-between;gap:8px}
.drive-name{font-weight:700;font-size:15px}
.drive-path{font-size:13px;color:var(--mut);overflow-wrap:anywhere;word-break:break-all;margin-top:6px}
.drive-meta{font-size:13px;margin-top:6px;overflow-wrap:anywhere}
.drive-badge{font-size:12px;font-weight:700;color:var(--acc);white-space:nowrap}
.seg button:disabled{opacity:1;cursor:default}
.row2 .seg{display:flex}.row2 .seg button{flex:1}
.sec{font-size:12px;font-weight:700;letter-spacing:.6px;text-transform:uppercase;color:var(--mut);margin:18px 0 6px;padding-top:12px;border-top:1px solid var(--line)}
.more .sec:first-child{margin-top:0;padding-top:0;border-top:0}
.btns{display:grid;grid-template-columns:1fr 1fr;gap:8px;margin:10px 0 2px}.btns button,.btns .btn{width:100%;text-align:center;padding:11px 8px}
.hint{font-size:12px;color:var(--mut);margin:4px 0 0}
.note{font-size:12.5px;color:var(--mut);margin:2px 0 8px}
.tag{font-size:11px;padding:2px 7px;border-radius:6px;background:#203528;color:var(--acc);margin-left:6px;vertical-align:2px;white-space:nowrap}

a.btn{font-size:15px;padding:11px 16px;border-radius:12px;font-weight:700;text-decoration:none;display:inline-block;background:var(--acc);color:#05200f}
a.btn.ghost{background:var(--card2);color:var(--fg);border:1px solid var(--line)}
.foot{display:flex;flex-wrap:wrap;align-items:center;justify-content:space-between;gap:10px;margin-top:14px;padding-top:12px;border-top:1px solid var(--line)}
.foot .btn{font-size:13px;padding:8px 12px}
.sumbar{display:flex;align-items:center;justify-content:space-between;gap:8px;margin-top:12px}
.sumbar .t{font-size:13px;font-weight:700;min-width:0;overflow-wrap:anywhere}.sumbar span{display:flex;gap:8px}
.sumbar button{padding:7px 14px;font-size:13px}
#sumbox{width:100%;min-height:180px;margin-top:6px;background:var(--card2);color:var(--fg);border:1px solid var(--line);border-radius:12px;font:12px ui-monospace,monospace;padding:10px}
"""

PAGE = """<!doctype html><html><head><meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1">
<title>ATL WebOS</title><link rel=icon href=/logo.png><style>%(css)s</style></head><body><div class=wrap>
<header><img src=/logo.png alt=""><div><h1>ATL WebOS</h1><small>Android apps on your TV</small></div></header>
<div class=card><h2>Add an app</h2>
<div class=drop id=drop onclick="document.getElementById('file').click()"><b>Choose an app or drop it here</b>
<small>APK, APKS, XAPK or APKM &middot; 32-bit ARM</small></div>
<input type=file id=file accept=".apk,.apks,.xapk,.apkm,.aab,application/vnd.android.package-archive,application/zip,application/octet-stream" hidden>
<div class=or>or from a link</div>
<div class=urlrow><input type=text id=url placeholder="https://example.com/app.apk"><button id=go>Install</button></div>
<div class=prog id=prog><span id=pt>Working...</span><div class=bar><i></i></div><small style="color:var(--mut)">Keep ATL WebOS open on the TV.</small></div>
<div class=msg id=msg></div></div>
<div class="card gen" id=gen><div class=head onclick="$('gen').classList.toggle('open')"><div class=txt><h2 style="margin:0">General settings</h2></div><div class=chev id=genchev></div></div>
<div class=more id=genbody></div><div class=msg id=gmsg></div></div>
<div class=card><h2>Installed apps</h2><div id=apps><div class=empty>Loading...</div></div>
<div id=legacy></div>
<div class=foot><span class=hint>Problem with an app? Make it happen, then tap Get report.</span><a class="btn ghost" href="/api/report?id=all">Report for all apps</a> <button class=bad onclick="rmAll()">Remove all apps</button></div>
<div class=msg id=rmsg></div><div id=sumwrap hidden><div class=sumbar><span class=t id=sumtitle>Summary</span><span><button id=sumcopy onclick="copyBox()">Copy</button><button class=ghost onclick="$('sumwrap').hidden=true">Hide</button></span></div><textarea id=sumbox readonly></textarea></div></div>
<div class=card><h2>Storage</h2><div id=storage><div class=empty>Loading...</div></div><div class=msg id=smsg></div>
<div class=hint>Use a FAT32, exFAT or NTFS stick, plugged in after the TV has started. Apps moved to it need it to start.</div></div>
<div class=card><h2>Activity</h2><div class=log id=log></div></div>
</div><script>
const $=id=>document.getElementById(id);let busy=false;
function msg(t,c){const m=$('msg');m.textContent=t||'';m.className='msg '+(c||'')}
function prog(on,t){$('prog').className='prog'+(on?' on':'');if(t)$('pt').textContent=t;busy=on;$('go').disabled=on}
async function api(u,body,h){const r=await fetch(u,{method:'POST',body:body,headers:h||{'Content-Type':'application/json'}});
 if(r.status==403){location.reload();return {ok:false,msg:'PIN needed'}}return r.json()}
async function run(u,body,h,label){if(busy)return;msg('');prog(true,label);try{const j=await api(u,body,h);msg(j.msg,j.ok?'ok':'err')}
 catch(e){msg('Lost the connection: is ATL WebOS still open on the TV?','err')}prog(false);refresh()}
$('go').onclick=()=>{const u=$('url').value.trim();if(!/^https?:\\/\\//.test(u)){msg('Paste a link that starts with http(s)://','err');return}
 run('/api/url',JSON.stringify({url:u}),null,'Downloading and installing...')};
function upload(f){if(!f)return;if(!/\\.(apk|apks|xapk|apkm|aab|zip)$/i.test(f.name)&&f.type!='application/vnd.android.package-archive'&&f.type!='application/zip'&&f.type!='application/octet-stream'&&f.type!=''){msg('That is not an APK or bundle (.apk, .apks, .xapk)','err');return}
 run('/api/upload?name='+encodeURIComponent(f.name),f,{'Content-Type':'application/octet-stream'},'Uploading '+f.name+' and installing...')}
$('file').onchange=e=>upload(e.target.files[0]);const d=$('drop');
['dragenter','dragover'].forEach(n=>d.addEventListener(n,e=>{e.preventDefault();d.classList.add('on')}));
['dragleave','drop'].forEach(n=>d.addEventListener(n,e=>{e.preventDefault();d.classList.remove('on')}));
d.addEventListener('drop',e=>upload(e.dataTransfer.files[0]));
function esc(t){return (t||'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]))}
function seg(id,key,val,opts){return '<span class=seg>'+opts.map(o=>'<button class="'+(o[0]==val?'sel':'')+'" onclick="set(\\''+id+'\\',\\''+key+'\\',\\''+o[0]+'\\')">'+o[1]+'</button>').join('')+'</span>'}
async function set(id,k,v){const b={id:id};b[k]=(k=='cursor'||k=='hw')?v=='on':v;const j=await api('/api/settings',JSON.stringify(b));msg(j.msg,j.ok?'ok':'err');refresh()}
function rm(id,t){if(confirm('Uninstall '+t+' from the TV?'))run('/api/remove',JSON.stringify({id:id}),null,'Uninstalling '+t+'...')}
function rmAll(){if(confirm('Remove ALL Android apps from the TV? The manager itself stays.'))run('/api/remove-all','{}',null,'Removing all apps...')}
function rmLegacy(b){const t=b.dataset.title;if(confirm('Remove leftover '+t+' from the TV? This deletes the app and its data.'))run('/api/legacy-remove',JSON.stringify({id:b.dataset.id,drive:b.dataset.drive,kind:b.dataset.kind}),null,'Removing '+t+'...')}
async function rmLegacyAll(){const items=window._legacy||[];if(!items.length)return;if(!confirm('Remove all '+items.length+' leftovers from the old ATL WebOS? This deletes each app and its data.'))return;prog(true,'Removing leftovers...');let ok=0,bad=0;for(const it of items){try{const j=await api('/api/legacy-remove',JSON.stringify({id:it.id,drive:it.drive||'',kind:it.kind}));if(j.ok)ok++;else bad++}catch(e){bad++}}prog(false);msg(bad?('Removed '+ok+' leftovers, '+bad+' failed'):('Removed '+ok+' leftovers'),bad?'err':'ok');refresh()}
function legacyCard(items){window._legacy=items||[];if(!items||!items.length)return '';let h='<div class=sec>Left over from the old ATL WebOS</div><div class=hint>Left by an older version or a removed app. Nothing is deleted until you tap Remove.</div>';items.forEach(a=>{h+='<div class=row2><span class=lbl>'+esc(a.title)+'</span><span>'+a.mb+' MB &middot; '+(a.kind=='manager'?'old manager':a.kind=='usb-runtime'?'runtime on USB':'app')+' &nbsp;<button class=bad style="padding:6px 10px;font-size:13px" data-id="'+a.id+'" data-drive="'+(a.drive||'')+'" data-kind="'+a.kind+'" data-title="'+esc(a.title)+'" onclick="rmLegacy(this)">Remove</button></span></div>'});h+='<div class=btns><button class=bad onclick="rmLegacyAll()">Remove all leftovers</button></div>';return h}
function rb(id,t){run('/api/rebuild',JSON.stringify({id:id}),null,'Reinstalling '+t+'...')}
function rmsg(t,c){const m=$('rmsg');m.textContent=t;m.className='msg '+(c||'');m.scrollIntoView({block:'nearest'})}
/* the page is plain http on the home network, where browsers allow the clipboard API only on localhost; there
   the textarea is selected and copied with execCommand, which works from a tap (the Copy button) */
function selBox(){const b=$('sumbox');b.focus();b.select();try{b.setSelectionRange(0,b.value.length)}catch(e){}}
function execCopy(){try{return document.execCommand('copy')}catch(e){return false}}
function clip(t){if(navigator.clipboard&&window.isSecureContext)return navigator.clipboard.writeText(t).then(()=>true,()=>{selBox();return execCopy()});
 selBox();return Promise.resolve(execCopy())}
function copyBox(){const btn=$('sumcopy');clip($('sumbox').value).then(ok=>{btn.textContent=ok?'Copied':'Copy failed: select the text';
 setTimeout(()=>{btn.textContent='Copy'},2500)})}
function copyText(t,title){$('sumbox').value=t;$('sumtitle').textContent='Summary: '+(title||'app');$('sumwrap').hidden=false;
 return clip(t).then(ok=>ok?'Summary copied: paste it into your bug report. It is also shown below.':'Tap Copy below to copy the summary, then paste it into your bug report.')}
function sum(id){const a=(window._apps||[]).find(x=>x.id==id);fetch('/api/summary?id='+id,{cache:'no-store'}).then(r=>{if(!r.ok)throw 0;return r.text()})
 .then(t=>copyText(t,a&&a.title)).then(m=>rmsg(m,'ok')).catch(()=>rmsg('Could not get the summary','err'))}
async function xl(id,on){const j=await api('/api/extra',JSON.stringify({id:id,on:on}));rmsg(j.msg,j.ok?'ok':'err');refresh()}
function sm(t,c){const m=$('smsg');m.textContent=t;m.className='msg '+(c||'')}
async function useDrive(m){const j=await api('/api/storage/use',JSON.stringify({mount:m}));sm(j.msg,j.ok?'ok':'err');refresh()}
async function mv(id,to){if(busy)return;sm('');prog(true,to=='usb'?'Moving to the USB drive...':'Moving back to internal storage...');try{const j=await api('/api/storage/move',JSON.stringify({id:id,to:to}));sm(j.msg,j.ok?'ok':'err')}catch(e){sm('Lost the connection: is ATL WebOS still open on the TV?','err')}prog(false);refresh()}
function storageCard(s){
 if(!s)return '<div class=empty>Loading...</div>';
 let h='<div class=row2><span class=lbl>Internal storage</span><span>'+(s.internal_free_mb==null?'?':s.internal_free_mb+' MB free')+'</span></div>';
 if(s.jail&&!s.jail.ok)h+='<div class=msg err>USB move is off: '+esc(s.jail.reason||'no verified jail files for this TV')+'</div>';
 if(!s.drives.length)h+='<div class=hint>No USB stick found.</div>';
 s.drives.forEach(d=>{
  const fs=(d.fstype&&d.fstype!='?')?esc(d.fstype):'filesystem unknown';
  const free=d.free_mb==null?'free space unknown':d.free_mb+' MB free';
  const where=d.mounted?'separate drive':'on internal storage';
  h+='<div class=drive><div class=drive-top><span class=drive-name>USB drive &middot; '+esc(d.dev)+'/'+esc(d.part)+'</span>'+
   (d.usable?(s.atl_drive==d.mount?'<span class=drive-badge>app-data drive</span>':'<button class=ghost style="padding:6px 10px;font-size:13px" onclick="useDrive(\\''+d.mount+'\\')">Use for app data</button>'):'')+
   '</div><div class=drive-path>'+esc(d.mount)+'</div>'+
   '<div class=drive-meta>'+fs+' &middot; '+free+' &middot; '+where+'</div>'+
   (d.usable?'':'<div class=drive-meta style="color:var(--bad)">'+esc(d.reason||'not usable')+'</div>')+'</div>';
 });
 const blocked=s.apps.filter(a=>a.on_usb&&!a.usb_ok);
 if(blocked.length)h+='<div class=msg err>USB drive not connected — reconnect '+(blocked[0].usb_drive||'it')+' to use: '+blocked.map(a=>esc(a.title)).join(', ')+'</div>';
 return h}
const open_={};let last='';
function tog(id){open_[id]=!open_[id];const e=document.getElementById('a_'+id.replace(/\\./g,'_'));if(e)e.classList.toggle('open',!!open_[id])}
const CHEV='<svg width=18 height=18 viewBox="0 0 24 24"><path d="M6 9l6 6 6-6" fill=none stroke="#e8eaf0" stroke-width=2.4 stroke-linecap=round stroke-linejoin=round></path></svg>';
$('genchev').innerHTML=CHEV;let lastGen='';
function genCard(g){const b=(v,t)=>'<button class="'+(g.memguard==v?'sel':'')+'" data-v='+v+' onclick="gset(this)">'+t+'</button>';
 return '<div class=row2><span class=lbl>Memory guard</span><span class=seg>'+b('off','Off')+b('on','On')+'</span></div>'+
 '<div class=hint>On (the default): an app closes itself when the TV is about to run out of memory (under 10 MB free), before webOS restarts the TV. Off: apps keep running, and webOS may restart the TV if memory runs out. Applies to every app the next time it starts.</div>'}
async function gset(e){const j=await api('/api/general',JSON.stringify({memguard:e.dataset.v}));const m=$('gmsg');m.textContent=j.msg||'';m.className='msg '+(j.ok?'ok':'err');refresh()}
function card(a){const q=esc(a.title).replace(/'/g,'');return '<div class="app'+(open_[a.id]?' open':'')+'" id="a_'+a.id.replace(/\\./g,'_')+'">'+
 '<div class=head onclick="tog(\\''+a.id+'\\')"><img src="/icon?id='+a.id+'&v='+encodeURIComponent(a.ver)+'" alt="" width=56 height=56 style="border-radius:13px">'+
 '<div class=txt><div class=t>'+esc(a.title)+(a.leanback?'<span class=tag>TV app</span>':'')+'</div><div class=p>'+esc(a.pkg)+' &middot; '+a.mb+' MB</div></div>'+
 '<div class=chev>'+CHEV+'</div></div><div class=more>'+
 '<div class=sec>App settings</div>'+
 '<div class=row2><span class=lbl>Movement</span>'+seg(a.id,'dpad',a.dpad,[['keys','Focus'],['mouse','Cursor']])+'</div>'+
 (a.dpad=='mouse'?'<div class=row2><span class=lbl>Cursor arrow</span>'+seg(a.id,'cursor',a.cursor?'on':'off',[['on','Show'],['off','Hide']])+'</div>':'')+
 '<div class=row2><span class=lbl>Video</span>'+seg(a.id,'hw',a.hw?'on':'off',[['on','Hardware'],['off','Software']])+'</div>'+
 (a.hw?'<div class=row2><span class=lbl>A/V pipeline</span>'+seg(a.id,'av',a.av,[['old','Old'],['new','New']])+'</div>':'')+
 '<div class=row2><span class=lbl>Drawing</span>'+seg(a.id,'skia',a.skia,[['off','Standard'],['gpu','Skia']])+'</div>'+
 '<div class=row2><span class=lbl>Startup</span>'+seg(a.id,'startup',a.startup,[['normal','Normal'],['speed','Optimize']])+'</div>'+
 '<div class=row2><span class=lbl>CPU buffers</span>'+seg(a.id,'buffers',a.buffers,[['auto','Auto'],['small','Low RAM']])+'</div>'+
 '<div class=row2><span class=lbl>Storage</span><span class=seg><button class="'+(a.usb[0]?'':'sel')+'"'+(a.usb[0]?'':' disabled')+' onclick="mv(\\''+a.id+'\\',\\'internal\\')">Internal</button><button class="'+(a.usb[0]?'sel':'')+'"'+(a.usb[0]?' disabled':'')+' onclick="mv(\\''+a.id+'\\',\\'usb\\')">USB</button></span>'+(a.usb[0]&&!a.usb[1]?' <b style="color:var(--bad)">USB drive missing</b>':'')+(a.usb_cache_bad?' <b style="color:var(--bad)">USB copy damaged: move it back to Internal</b>':'')+'</div>'+
 '<div class=btns><button class=ghost onclick="rb(\\''+a.id+'\\',\\''+q+'\\')">Reinstall</button><button class=bad onclick="rm(\\''+a.id+'\\',\\''+q+'\\')">Uninstall</button></div>'+
 '<div class=sec>Logging</div>'+
 '<div class=row2><span class=lbl>Extra logging</span><span class=seg><button class="'+(a.xl?'':'sel')+'" onclick="xl(\\''+a.id+'\\',false)">Off</button>'+
 '<button class="'+(a.xl?'sel':'')+'" onclick="xl(\\''+a.id+'\\',true)">On</button></span></div>'+
 (a.xl&&a.xl_once?'<div class=hint>Installed by an older ATL WebOS: extra logging covers only the next start. Tap Reinstall once so it stays on.</div>':'')+
 '<div class=btns><a class=btn href="/api/report?id='+a.id+'">Get report</a>'+
 '<button class=ghost onclick="sum(\\''+a.id+'\\')">Copy summary</button></div></div></div>'}
async function refresh(){let s;try{s=await (await fetch('/api/state',{cache:'no-store'})).json()}catch(e){return}
 if(s.auth===false){location.reload();return}
 $('log').textContent=s.status||'';if(s.busy&&!busy){prog(true,'Busy: '+s.busy)}else if(!s.busy&&busy&&!$('go').disabled){prog(false)}
 $('storage').innerHTML=storageCard(s.storage);window._apps=s.apps;
 if(s.general){const gk=JSON.stringify(s.general);if(gk!==lastGen){lastGen=gk;$('genbody').innerHTML=genCard(s.general)}}
 const key=JSON.stringify(s.apps);if(key===last)return;last=key;
 $('apps').innerHTML=s.apps.length?s.apps.map(card).join(''):'<div class=empty>No apps yet. Add your first one above.</div>'
 $('legacy').innerHTML=legacyCard(s.legacy);}
refresh();setInterval(refresh,3000);
</script></body></html>"""

LOGIN = """<!doctype html><html><head><meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1">
<title>ATL WebOS</title><link rel=icon href=/logo.png><style>%s
.pin{max-width:380px;margin:12vh auto;text-align:center}.pin img{width:96px;border-radius:22px}
.pin input{font-size:34px;letter-spacing:12px;text-align:center;width:220px;padding:12px;border-radius:14px;border:1px solid var(--line);background:var(--card2);color:var(--fg);margin:18px 0}
</style></head><body><div class=pin><img src=/logo.png alt=""><h1>ATL WebOS</h1><p style="color:var(--mut)">Enter the PIN shown on the TV</p><p style="color:var(--mut);font-size:14px">The connection is not encrypted. The PIN and the login end when ATL WebOS closes on the TV.</p>
<form method=post action=/pin><input name=pin inputmode=numeric maxlength=4 autocomplete=off autofocus><br><button>Continue</button></form>%s</div></body></html>"""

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
                z, summary, name = problem_report(urllib.parse.parse_qs(u.query).get("id", [""])[0])
            except ValueError:
                return self.send(404, "no such app", "text/plain")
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
        if path.path == "/api/upload":
            if n <= 0 or n > MAX_APK:
                return self.send(400, json.dumps({"ok": False, "msg": "file too big or empty"}), "application/json")
            if lock.locked():
                return self.send(200, json.dumps({"ok": False, "msg": "busy: %s" % busy["what"]}), "application/json")
            os.makedirs(WORK, exist_ok=True)
            tmp = os.path.join(WORK, "up-%d.apk" % threading.get_ident())
            left = n
            status("receiving %s (%.1f MB)" % (urllib.parse.parse_qs(path.query).get("name", ["file"])[0][:60], n / 1048576.0))
            with open(tmp, "wb") as f:
                while left > 0:
                    b = self.rfile.read(min(left, 1 << 16))
                    if not b:
                        break
                    f.write(b)
                    left -= len(b)
            name = urllib.parse.parse_qs(path.query).get("name", ["upload.apk"])[0][:60]
            ok, msg = work(from_upload, tmp, name)
        else:
            try:
                body = json.loads(self.rfile.read(min(n, 10000)) or b"{}")
            except ValueError:
                body = {}
            if path.path == "/api/url":
                ok, msg = work(from_url, str(body.get("url", "")).strip())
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
            elif path.path == "/api/settings" and "startup" in body:
                ok, msg = work(set_startup, str(body.get("id", "")), body.get("startup"))
            elif path.path == "/api/settings":
                ok, msg = set_settings(str(body.get("id", "")), body.get("dpad"),
                                       body.get("cursor") if isinstance(body.get("cursor"), bool) else None,
                                       body.get("hw") if isinstance(body.get("hw"), bool) else None,
                                       body.get("skia") if isinstance(body.get("skia"), bool) or body.get("skia") in ("off", "on", "gpu") else None,
                                       body.get("av") if body.get("av") in ("old", "new") else None, buffers=body.get("buffers"))
            else:
                return self.send(404, json.dumps({"ok": False, "msg": "?"}), "application/json")
        self.send(200, json.dumps({"ok": ok, "msg": msg}), "application/json")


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
        _ident = _rt_identity()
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
