"""Copy, verify, switch and roll back ordinary developer-mode USB moves."""
import glob
import os
import secrets
import shutil
import stat

ART_CACHE = os.path.join("run", "home", ".cache", "art", "arm")


def runtime_identity(manager):
    """the shared runtime's identity: the rt/IMAGE name plus the sha256 of the boot image
    (rt/atl/lib/java/dex/art/oat/arm/boot.art and boot.oat). Two builds can share the IMAGE
    name while differing in boot.art/boot.oat, and that difference invalidates every ART
    cache (D3: the broken and fixed 0.2.100 slims shared a name but differed in exactly
    those two files, and the startup move-home check stayed silent). A boot file that is
    absent or unreadable contributes an empty slot (name-only for that file) — the
    identity never fails. Old name-only records won't match, which safely triggers one
    move-home. "" if the IMAGE name itself is unreadable."""
    try:
        name = open(os.path.join(manager, "rt", "IMAGE")).read().strip()
    except OSError:
        return ""
    parts = [name]
    for rel in ("atl/lib/java/dex/art/oat/arm/boot.art",
                "atl/lib/java/dex/art/oat/arm/boot.oat"):
        try:
            parts.append(_file_sha256(os.path.join(manager, "rt", rel)))
        except OSError:
            parts.append("")
    return "|".join(parts)


def art_cache_complete(d):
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


def usb_cache_has_zero_bytes(d):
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


def tree_stats(path):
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
    whole copy with a bare EACCES. Links to files are copied as files, other symlinks re-created, FIFOs are re-created, sockets and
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
            if stat.S_ISLNK(st.st_mode) and not os.path.isfile(s):
                os.symlink(os.readlink(s), d)
            elif stat.S_ISDIR(st.st_mode):
                _copytree_tolerant(s, d, skipped)
            elif stat.S_ISREG(st.st_mode) or stat.S_ISLNK(st.st_mode):
                # a link to a file (the ART cache's links to the shared runtime cache) becomes the file:
                # FAT and exFAT have no links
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
    return tree_stats(dst) + (skipped,)


def remove_tree(path):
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


def chmod_tree_world(path):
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


def stage_move(src, dst, staged, log):
    """Copy and verify before scheduling a switch. Keep both originals until all links resolve.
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
            except OSError as exc:
                return False, "cannot restore %s (%s)" % (cands[-1], exc)
    if not os.path.exists(src):
        return True, "nothing to move"
    if os.path.lexists(dst):
        # a stale copy from an earlier failed move: the original is intact at src, so drop it and retry
        log("move: removing stale USB copy", dst)
        remove_tree(dst)
    n0, b0 = tree_stats(src)
    sha0 = _file_sha256(src) if os.path.isfile(src) else None
    try:
        n1, b1, skipped = _copy_to_usb(src, dst)
    except OSError as e:
        remove_tree(dst)
        return False, "copy failed (%s)" % e
    if skipped:
        remove_tree(dst)
        shown = ", ".join(p for p, _e in skipped[:3])
        if len(skipped) > 3:
            shown += " (+%d more)" % (len(skipped) - 3)
        return False, ("copy skipped %d unreadable entries (%s): the app made them private to itself — "
                       "launch the app once so its launcher can make its data readable, then retry"
                       % (len(skipped), shown))
    if (n0, b0) != (n1, b1) or (sha0 and _file_sha256(dst) != sha0):
        remove_tree(dst)
        return False, "copy did not verify (%d files/%d bytes -> %d files/%d bytes)" % (n0, b0, n1, b1)
    staged.append((src, dst))
    return True, "verified (%d files, %.1f MB)" % (n1, b1 / 1048576.0)


def switch_moves(staged):
    backups = []
    try:
        for src, dst in staged:
            bak = src + ".usb-bak"
            if os.path.lexists(bak):
                bak += "." + secrets.token_hex(6)
            os.rename(src, bak)
            backups.append((src, bak))
            os.symlink(dst, src)
            if not os.path.exists(src):
                raise OSError("USB link does not resolve")
            chmod_tree_world(dst)
    except OSError as exc:
        failed = []
        for src, bak in reversed(backups):
            try:
                if os.path.islink(src):
                    os.unlink(src)
                os.rename(bak, src)
            except OSError:
                failed.append(bak)
        if failed:
            return False, "Incomplete rollback. Keep the drive attached. Backups: " + ", ".join(failed)
        return False, "Switch failed (%s). Originals restored." % exc
    os.sync()  # the copies are only in the page cache: on the stick before the originals go
    for _, bak in backups:
        remove_tree(bak)
    return True, ""


def move_back(link, target, log):
    """reverse of _stage_move: copy the USB content back to link's location and remove the USB copy.
    Like _stage_move, a failed attempt leaves nothing behind: a stale .usb-back temp is dropped at entry and
    the temp is removed on copy/verify/switch failure, so a retry can work."""
    tmp = link + ".usb-back"
    if os.path.lexists(tmp):
        # a stale temp from an earlier failed move-back: link and target are intact, so dropping it is safe
        log("move-back: removing stale temp", tmp)
        remove_tree(tmp)
    n0, b0 = tree_stats(target)
    sha0 = _file_sha256(target) if os.path.isfile(target) else None
    try:
        n1, b1, skipped = _copy_to_usb(target, tmp)
    except OSError as e:
        return False, "copy failed (%s)" % e
    if skipped:
        remove_tree(tmp)
        shown = ", ".join(p for p, _e in skipped[:3])
        if len(skipped) > 3:
            shown += " (+%d more)" % (len(skipped) - 3)
        return False, ("copy skipped %d unreadable entries (%s): the USB copy has entries the manager "
                       "cannot read — the copy stays on the USB drive" % (len(skipped), shown))
    if (n0, b0) != (n1, b1) or (sha0 and _file_sha256(tmp) != sha0):
        remove_tree(tmp)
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
        remove_tree(tmp)
        return False, "switch failed (%s)" % e
    try:
        os.remove(linkbak)
    except OSError:
        pass
    os.sync()
    remove_tree(target)
    return True, "moved back (%d files, %.1f MB)" % (n1, b1 / 1048576.0)
