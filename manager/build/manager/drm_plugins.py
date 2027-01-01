"""DRM provider plugin discovery and installation for WebOS-ATL.

A provider plugin is a directory under run/drm/<name>/ (or rt/drm/<name>/ in a packaged
manager) with:
  manifest.json: {"name": "example", "arch": "arm", "abi": 1, "entry": "provider.so",
                  "probe": "provider-probe", "priority": 10}
  <entry>       the shared library implementing native/drm/atl_drm_provider.h
  <probe>       an executable run in an isolated child before the provider is enabled
The probe receives the entry path as its first argument and exit status 0 means usable on
this TV. Without a probe the plugin is skipped (fail closed). The chosen providers are
written as ENV_ lines to run/drm/active.conf; every app launcher reads that file and exports
ATL_DRM_PROVIDER. ATL itself still probes every provider in-process and falls back to
ClearKey/L3 stub when anything fails.

The manager page can install a bundle (.tar.gz/.tgz/.zip): it is unpacked safely into a
staging directory, its manifest and probe are checked, then it replaces run/drm/<name>/
transactionally and active.conf is refreshed.
"""
import json
import os
import re
import shutil
import signal
import subprocess
import tarfile
import tempfile
import threading
import time
import zipfile

ABI = 1
ARCH = "arm"
PROBE_TIMEOUT = 5
MAX_BUNDLE = 64 << 20
MAX_ENTRIES = 256
_NAME_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]{0,63}\Z")
_refresh_lock = threading.RLock()


def _safe_parts(name, is_dir=False):
    if not isinstance(name, str) or not name or "\0" in name or "\\" in name:
        raise ValueError("unsafe path in plugin bundle")
    n = name
    while n.startswith("./"):
        n = n[2:]
    if is_dir:
        n = n.rstrip("/")
    if not n or n.startswith("/"):
        raise ValueError("unsafe path in plugin bundle")
    parts = n.split("/")
    if any(p in ("", ".", "..") for p in parts):
        raise ValueError("unsafe path in plugin bundle")
    return parts


def _read_manifest(plugin_dir, require_name=False, require_exec=True):
    d = str(plugin_dir)
    mp = os.path.join(d, "manifest.json")
    try:
        with open(mp, "r", encoding="utf-8") as f:
            m = json.load(f)
    except (OSError, ValueError, TypeError) as e:
        raise ValueError("manifest.json is not valid JSON: %s" % e)
    if not isinstance(m, dict):
        raise ValueError("manifest.json must contain an object")
    if type(m.get("abi")) is not int or m.get("abi") != ABI or m.get("arch") != ARCH:
        raise ValueError("manifest.json is not for abi %d / %s" % (ABI, ARCH))
    entry = m.get("entry")
    probe = m.get("probe")
    if not isinstance(entry, str) or not isinstance(probe, str) or not entry or not probe:
        raise ValueError("manifest.json needs entry and probe filenames")
    if os.path.basename(entry) != entry or os.path.basename(probe) != probe:
        raise ValueError("manifest.json entry/probe must be filenames")
    raw_name = m.get("name")
    if raw_name is not None and not isinstance(raw_name, str):
        raise ValueError("manifest.json name must be a string")
    if require_name:
        if not raw_name or not _NAME_RE.match(raw_name):
            raise ValueError("manifest.json name must be letters, digits, . _ - (max 64)")
        label = raw_name
    else:
        label = raw_name if isinstance(raw_name, str) and raw_name else os.path.basename(d)
    ep = os.path.join(d, entry)
    pp = os.path.join(d, probe)
    if (not os.path.isfile(ep) or os.path.islink(ep)
            or not os.path.isfile(pp) or os.path.islink(pp)
            or not os.access(ep, os.R_OK)):
        raise ValueError("manifest.json entry/probe files are missing")
    if require_exec and not os.access(pp, os.X_OK):
        raise ValueError("plugin probe is not executable")
    try:
        priority = int(m.get("priority", 0))
    except (TypeError, ValueError, OverflowError):
        priority = 0
    return {
        "root": d,
        "name": raw_name if isinstance(raw_name, str) and raw_name else os.path.basename(d),
        "label": label,
        "priority": priority,
        "entry": ep,
        "probe": pp,
    }


def _candidate(root, name):
    if name.startswith("."):
        return None
    try:
        d = os.path.join(root, name)
        if not os.path.isdir(d):
            return None
        return _read_manifest(d, require_name=False, require_exec=True)
    except Exception:
        return None


def _candidates(root):
    try:
        names = sorted(os.listdir(root))
    except OSError:
        return []
    out = []
    for name in names:
        c = _candidate(root, name)
        if c is not None:
            out.append(c)
    return out


def _probe_all(candidates, timeout):
    """Run every probe concurrently, sharing one deadline; return successful candidates."""
    running = []
    results = []
    try:
        for c in candidates:
            try:
                p = subprocess.Popen([c["probe"], c["entry"]], stdin=subprocess.DEVNULL,
                                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                     close_fds=True, start_new_session=True)
                running.append((p, c))
            except Exception:
                continue
        deadline = time.monotonic() + timeout
        while running:
            still = []
            for p, c in running:
                rc = p.poll()
                if rc is None:
                    still.append((p, c))
                elif rc == 0:
                    results.append(c)
            running = still
            if not running:
                break
            left = deadline - time.monotonic()
            if left <= 0:
                break
            time.sleep(min(0.02, left))
        for p, _c in running:
            try:
                os.killpg(p.pid, signal.SIGKILL)
            except OSError:
                try:
                    p.kill()
                except OSError:
                    pass
            try:
                p.wait(timeout=1)
            except Exception:
                pass
        running = []
    finally:
        # An interrupted refresh must not leave probe processes behind.
        for p, _c in running:
            try:
                os.killpg(p.pid, signal.SIGKILL)
            except OSError:
                pass
            try:
                p.wait(timeout=1)
            except Exception:
                pass
    return results


def refresh(manager_dir, run_dir, probe_timeout=PROBE_TIMEOUT):
    """Probe plugins concurrently and write run/drm/active.conf (atomic, 0644)."""
    with _refresh_lock:
        roots = [os.path.join(run_dir, "drm"), os.path.join(manager_dir, "rt", "drm")]
        found = []
        for root in roots:
            found.extend(_candidates(root))
        found = _probe_all(found, probe_timeout)
        found.sort(key=lambda p: (-p["priority"], p["label"], p["entry"]))
        lines = ["# generated by drm_plugins.refresh; do not edit"]
        if found:
            lines.append("ENV_ATL_DRM_PROVIDER=" + ":".join(p["entry"] for p in found))
        outdir = os.path.join(run_dir, "drm")
        out = os.path.join(outdir, "active.conf")
        try:
            os.makedirs(outdir, exist_ok=True)
            tmp = out + ".tmp.%d" % os.getpid()
            with open(tmp, "w", encoding="utf-8") as f:
                f.write("\n".join(lines) + "\n")
            os.chmod(tmp, 0o644)
            os.replace(tmp, out)
        except OSError:
            pass
        return [p["label"] for p in found]


def _extract_zip(path, dest):
    with zipfile.ZipFile(path) as z:
        infos = z.infolist()
        if len(infos) > MAX_ENTRIES:
            raise ValueError("plugin bundle has too many entries")
        total = 0
        for info in infos:
            mode = (info.external_attr >> 16) & 0xFFFF
            ftype = mode & 0o170000
            is_dir = info.is_dir() or ftype == 0o040000
            if not is_dir and ftype not in (0, 0o100000):
                raise ValueError("plugin bundle contains a link or special file")
            if is_dir and ftype not in (0, 0o040000):
                raise ValueError("plugin bundle contains a link or special file")
            parts = _safe_parts(info.filename, is_dir)
            target = os.path.join(dest, *parts)
            if is_dir:
                os.makedirs(target, exist_ok=True)
                continue
            if info.file_size < 0 or total + info.file_size > MAX_BUNDLE:
                raise ValueError("plugin bundle is too large")
            total += info.file_size
            os.makedirs(os.path.dirname(target), exist_ok=True)
            if os.path.lexists(target):
                raise ValueError("plugin bundle has duplicate files")
            with z.open(info) as src, open(target, "xb") as dst:
                shutil.copyfileobj(src, dst, 65536)
            os.chmod(target, 0o644)


def _extract_tar(path, dest):
    with tarfile.open(path, "r:*") as t:
        members = t.getmembers()
        if len(members) > MAX_ENTRIES:
            raise ValueError("plugin bundle has too many entries")
        total = 0
        for m in members:
            if m.isdir():
                parts = _safe_parts(m.name, True)
                os.makedirs(os.path.join(dest, *parts), exist_ok=True)
                continue
            if not m.isreg():
                raise ValueError("plugin bundle contains a link or special file")
            parts = _safe_parts(m.name, False)
            if m.size < 0 or total + m.size > MAX_BUNDLE:
                raise ValueError("plugin bundle is too large")
            total += m.size
            target = os.path.join(dest, *parts)
            os.makedirs(os.path.dirname(target), exist_ok=True)
            if os.path.lexists(target):
                raise ValueError("plugin bundle has duplicate files")
            src = t.extractfile(m)
            if src is None:
                raise ValueError("plugin bundle has an unreadable file")
            with src, open(target, "xb") as dst:
                shutil.copyfileobj(src, dst, 65536)
            os.chmod(target, 0o644)


def _extract_bundle(path, dest):
    try:
        is_zip = zipfile.is_zipfile(path)
    except OSError:
        is_zip = False
    if is_zip:
        _extract_zip(path, dest)
        return
    try:
        is_tar = tarfile.is_tarfile(path)
    except (OSError, tarfile.TarError):
        is_tar = False
    if is_tar:
        _extract_tar(path, dest)
        return
    raise ValueError("plugin bundle must be a .zip, .tar.gz or .tgz file")


def _bundle_root(extract_dir):
    if os.path.isfile(os.path.join(extract_dir, "manifest.json")):
        return extract_dir
    entries = os.listdir(extract_dir)
    if len(entries) == 1:
        d = os.path.join(extract_dir, entries[0])
        if os.path.isdir(d) and os.path.isfile(os.path.join(d, "manifest.json")):
            return d
    raise ValueError("plugin bundle needs manifest.json at its root or in one top-level folder")


def install_plugin(archive_path, manager_dir, run_dir, bundle_name="plugin", probe_timeout=PROBE_TIMEOUT):
    """Install an uploaded plugin bundle transactionally; returns (ok, message)."""
    drm_root = os.path.join(run_dir, "drm")
    os.makedirs(drm_root, exist_ok=True)
    staging = tempfile.mkdtemp(prefix=".staging-", dir=drm_root)
    target = None
    backup = None
    moved_old = False
    try:
        with _refresh_lock:
            extract_dir = os.path.join(staging, "extract")
            os.mkdir(extract_dir)
            _extract_bundle(archive_path, extract_dir)
            root = _bundle_root(extract_dir)
            meta = _read_manifest(root, require_name=True, require_exec=False)
            name = meta["name"]
            if name == "active.conf" or not _NAME_RE.match(name):
                raise ValueError("invalid plugin name")
            os.chmod(meta["entry"], 0o644)
            os.chmod(meta["probe"], 0o755)
            meta = _read_manifest(root, require_name=True, require_exec=True)
            if not _probe_all([meta], probe_timeout):
                raise ValueError("plugin probe failed or timed out on this TV")
            target = os.path.join(drm_root, name)
            backup = os.path.join(drm_root, ".old-%s-%d" % (name, os.getpid()))
            if os.path.lexists(backup):
                shutil.rmtree(backup, ignore_errors=True)
            if os.path.lexists(target):
                os.replace(target, backup)
                moved_old = True
            try:
                os.replace(root, target)
            except Exception:
                if moved_old and os.path.lexists(backup):
                    os.replace(backup, target)
                    moved_old = False
                raise
            moved_old = False
            if os.path.lexists(backup):
                shutil.rmtree(backup, ignore_errors=True)
            refresh(manager_dir, run_dir, probe_timeout)
            return True, "installed DRM plugin %s (applies to apps on next start)" % name
    except Exception as e:
        if moved_old and target and backup and os.path.lexists(backup):
            try:
                if os.path.lexists(target):
                    shutil.rmtree(target, ignore_errors=True)
                os.replace(backup, target)
            except OSError:
                pass
        return False, str(e) or "plugin install failed"
    finally:
        shutil.rmtree(staging, ignore_errors=True)


def remove_plugin(manager_dir, run_dir, name, probe_timeout=PROBE_TIMEOUT):
    if not isinstance(name, str) or not _NAME_RE.match(name) or name == "active.conf":
        return False, "invalid plugin name"
    with _refresh_lock:
        target = os.path.join(run_dir, "drm", name)
        if not os.path.isdir(target):
            return False, "no such plugin"
        trash = os.path.join(run_dir, "drm", ".removed-%s-%d" % (name, os.getpid()))
        try:
            os.replace(target, trash)
            shutil.rmtree(trash, ignore_errors=True)
        except OSError as e:
            return False, "could not remove %s: %s" % (name, e)
        refresh(manager_dir, run_dir, probe_timeout)
    return True, "removed DRM plugin %s" % name


def installed_plugins(manager_dir, run_dir):
    """Cheap listing for the manager page (does not execute probes)."""
    active = set()
    try:
        with open(os.path.join(run_dir, "drm", "active.conf"), "r", encoding="utf-8") as f:
            for line in f:
                if line.startswith("ENV_ATL_DRM_PROVIDER="):
                    for p in line.split("=", 1)[1].strip().split(":"):
                        if p:
                            active.add(os.path.normpath(p))
    except OSError:
        pass
    out = []
    for root in (os.path.join(run_dir, "drm"), os.path.join(manager_dir, "rt", "drm")):
        try:
            names = sorted(os.listdir(root))
        except OSError:
            continue
        for name in names:
            if name.startswith("."):
                continue
            d = os.path.join(root, name)
            if not os.path.isdir(d):
                continue
            try:
                meta = _read_manifest(d, require_name=False, require_exec=False)
            except Exception:
                continue
            out.append({
                "name": name,
                "label": meta["label"],
                "priority": meta["priority"],
                "entry": os.path.basename(meta["entry"]),
                "active": os.path.normpath(meta["entry"]) in active,
                "builtin": root == os.path.join(manager_dir, "rt", "drm"),
            })
    out.sort(key=lambda p: p["label"])
    return out
