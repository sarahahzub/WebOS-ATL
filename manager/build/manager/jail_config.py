"""Select LG's verified developer jail configuration for this webOS version."""
import json
import os
import shutil
import subprocess
import time
import urllib.parse
import urllib.request

# LG's signed jail configs (developer.lge.com, the files Developer Mode apps use), per webOS major.minor release:
# (size in bytes, md5). Every one carries mountusbdir (USB sticks in the app jail). Taken from LG on 2026-12-05 for
# webOS 3.0 to 12.9, each signature verified (openssl smime); releases with the same file share a row's values.
# A pair is used only when it matches its release's row: never edit the files, any change breaks LG's signature.
# List only known major.minor pairs. Do not infer support for newer firmware.
KNOWN_JAIL_FILES = {
    version: (size, digest)
    for size, digest, versions in (
        (12711, "410cb71a593449bcaccf000134592c87",
         "3.0 3.1 3.2 3.3 3.4 3.5 3.6 3.7 3.8 3.9 4.0 4.1 4.2 4.3 4.4 4.5 4.6 4.7 4.8 4.9 5.0 10.0"),
        (12706, "5d7600be24998f1fb2d07fc52add55f9",
         "5.1 5.2 5.3 5.4 5.5 5.6 5.7 5.8 5.9 6.0"),
        (13218, "c3e565cd828ab97ab9957c5252f34b55",
         "6.1 6.2 6.3 6.4 6.5 6.6 6.7 6.8 6.9 7.0"),
        (13658, "032f5777ec3a35db01d64e43678c03e5",
         "7.1 7.2 7.3 7.4 7.5 7.6 7.7 7.8 7.9 8.0 8.1 8.2 8.3 8.4 8.5 8.6 8.7 8.8 8.9 9.0"),
        (13755, "2458053fabeb8110a066951fd254f975",
         "9.1 9.2 9.3 9.4 9.5 9.6 9.7 9.8 9.9"),
        (14199, "46922cc48f679ff69b49a34978279570",
         "10.1 10.2 10.3 10.4 10.5 10.6 10.7 10.8 10.9 11.0"),
        (14457, "7a7e166c4752c1f6af59530c54e74515",
         "11.1 11.2 11.3 11.4 11.5 11.6 11.7 11.8 11.9 12.0"),
        (14477, "b88268487d8428a29abdbfd4aa70f7f8",
         "12.1 12.2 12.3 12.4 12.5 12.6 12.7 12.8 12.9"),
    )
    for version in versions.split()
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


# The jail files ATL apps were tested with on a TV (LG's file for webOS 10.1 to 11.0). Every other release's file
# stays out of the apps until it is tested: webOS 11.2's made LG's jailer fail ("SETUP_JAIL_FAIL copyFile failed",
# issue #10), so the app went back to Home at once and never started. Without the files an app runs, only the move
# to USB is off.
TESTED_JAIL_MD5 = ("46922cc48f679ff69b49a34978279570",)


def jail_files(manager, run, log):
    """(conf_path, sig_path) of LG's signed jail config for this TV's webOS release when ATL apps were tested with
    that file (TESTED_JAIL_MD5), or (None, reason)"""
    conf, sig = lg_jail_files(manager, run, log)
    if conf and _file_md5(conf) not in TESTED_JAIL_MD5:
        return None, ("LG's jail file for webOS %s is not tested with ATL apps yet (on webOS 11.2 it stopped apps "
                      "from starting), so apps are built without it" % webos_release())
    return conf, sig


def lg_jail_files(manager, run, log):
    """(conf_path, sig_path) of LG's signed jail config for this TV's webOS release, or (None, reason).
    Order: the cached pair in run/ (verified), else the pair build.sh shipped in the manager's own
    folder (LG's 10.3 file) when it is this release's file, else a fresh download from LG
    (verified, throttled to once an hour). A pair that cannot be verified is never used: the move
    feature stays off and the page says why."""
    release = webos_release()
    cached_conf = os.path.join(run, "jail_app.conf")
    cached_sig = os.path.join(run, "jail_app.conf.sig")
    if os.path.isfile(cached_conf) and os.path.isfile(cached_sig) and _jail_pair_ok(cached_conf, cached_sig, release):
        return cached_conf, cached_sig
    bundled_conf = os.path.join(manager, "jail_app.conf")
    bundled_sig = os.path.join(manager, "jail_app.conf.sig")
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
