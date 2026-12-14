#!/usr/bin/env python3
"""bundleapk: install bundle / split APKs (32-bit only) in the no-root ATL manager.

The manager (nrmgr.py) installs a SINGLE APK per app. Users often have a bundle
instead: .apks (a ZIP of base.apk + split_config.*.apk, from SAI / bundletool),
.xapk (a ZIP with manifest.json + APKs, from APKPure), or .aab (an Android App
Bundle). The runtime is 32-bit only (runtime32, armeabi-v7a), so only 32-bit
splits are usable.

This module turns a bundle into ONE merged APK the manager can install:
  detect_bundle(path)  -> kind: "single" | "apks" | "apks-bundletool" | "xapk" | "aab"
  list_splits(path)    -> [{name, kind, abi, density, lang, size, ...}]
  select_splits(path)  -> (base_entry, [selected split entries], report)
  merge_to_apk(path, out_path) -> (out_path, report)

Merge approach (v1, the safe subset)
------------------------------------
The primary app.apk contains the base and ABI split. The manager also installs
a resource-only density APK as a second ATL input. What is merged:
  * native libraries: lib/armeabi-v7a/*.so from the ABI split (the whole point
    for 32-bit: without them a Flutter/Unity app crashes on start).
  * assets/: assets/* entries from the selected splits (plain files, safe).
What is NOT merged (kept from the base APK):
  * Keep the base manifest, dex and resource table intact. Android resolves the
    second APK's table and res/ together. Language splits are not installed.
  * The v1 signature files (META-INF/MANIFEST.MF, *.SF, *.RSA, *.DSA, *.EC, SIG-*) and the v2/v3 signing block
    are NOT carried over: rebuilding the ZIP invalidates the developer signature, so the merged APK is unsigned.
    The rest of the base's META-INF/ stays: META-INF/services/ is what java.util.ServiceLoader reads (GeForce NOW's
    OpenTelemetry finds its OkHttp sender there; without it the app ended at start with "No GrpcSenderProvider
    found"), and kotlin_module / version files are read at run time too.
    The ATL runtime does not enforce APK signatures (that is why the review
    flagged missing signature checks), so an unsigned merged APK installs and
    runs. If ATL ever enforces signatures, merged APKs would need re-signing.
  * OBB expansion files (Android/obb/...) are detected and reported but NOT
    installed in v1; the app will run without its expansion data.

Alignment: .so files are written STORED (uncompressed) and aligned to 4096
bytes, like zipalign does, so the runtime can load them straight from the APK.
Other entries are aligned to 4 bytes. Pure stdlib (zipfile/struct/json).

32-bit rule: the ABI split must be armeabi-v7a (or the base must already carry
lib/armeabi-v7a/). arm64-v8a / x86 / x86_64 splits are rejected. A bundle with
no 32-bit libraries at all is rejected ("no 32-bit (armeabi-v7a) libraries").

.aab: rejected with a clear message. Converting an .aab needs bundletool, which
needs Java; Java is not on the TV, so the manager cannot convert .aab at
install time. (bundletool + Java are available on Oracle for offline use.)

nrmgr.py integration (see BUNDLE-APK.md): the upload / from_url handlers should
call detect_bundle() first; if it is a bundle, run merge_to_apk() and install
the merged APK instead. This module does NOT import nrmgr.py (it is standalone
so the USB-storage work on nrmgr.py does not conflict).

  python3 bundleapk.py app.apks [out.apk]   -- detect + merge, print the report
"""

import json
import os
import struct
import sys
import zipfile

# ---------------------------------------------------------------- formats

ABI_SPLIT = {  # split-config spelling -> ABI directory spelling
    "armeabi": "armeabi",
    "armeabi_v7a": "armeabi-v7a",
    "arm64_v8a": "arm64-v8a",
    "x86": "x86",
    "x86_64": "x86_64",
}
ABI_32 = "armeabi-v7a"

DENSITIES = ("ldpi", "mdpi", "tvdpi", "hdpi", "xhdpi", "xxhdpi", "xxxhdpi",
             "nodpi", "anydpi")


class BundleError(Exception):
    """the file is a bundle but cannot be used (wrong ABI, missing base, ...)"""



def is_signature_file(name):
    """a v1 (JAR) signature file: META-INF/MANIFEST.MF, META-INF/<name>.SF/.RSA/.DSA/.EC or SIG-*, directly in META-INF/"""
    if not name.startswith("META-INF/") or "/" in name[9:]:
        return False
    base = name[9:].upper()
    return base == "MANIFEST.MF" or base.startswith("SIG-") or base.rsplit(".", 1)[-1] in ("SF", "RSA", "DSA", "EC")

def _is_zip(path):
    try:
        return zipfile.is_zipfile(path)
    except OSError:
        return False


def detect_bundle(path):
    """kind of the file: single | apks | apks-bundletool | xapk | aab | unknown.

    single = one plain APK. apks = SAI/APKMirror style (base.apk + splits, no
    toc.pb). apks-bundletool = bundletool APK set (toc.pb + splits/). xapk =
    APKPure container (manifest.json). aab = Android App Bundle (BundleConfig.pb
    or base/ module). unknown = not a ZIP / not recognised.
    """
    if not _is_zip(path):
        return "unknown"
    try:
        with zipfile.ZipFile(path) as z:
            names = set(z.namelist())
    except (OSError, ValueError, zipfile.BadZipFile):
        return "unknown"
    if "BundleConfig.pb" in names or any(n.startswith("base/") for n in names):
        return "aab"
    if "toc.pb" in names:
        return "apks-bundletool"
    if "manifest.json" in names:
        return "xapk"
    apks = [n for n in names if n.endswith(".apk")]
    if not apks:
        # no nested APKs: a plain APK is a ZIP with AndroidManifest.xml itself
        if "AndroidManifest.xml" in names:
            return "single"
        return "unknown"
    # a plain APK is itself a ZIP with AndroidManifest.xml at the top level
    if "AndroidManifest.xml" in names and len(apks) == 1:
        return "single"
    if any(n in ("base.apk", "base-master.apk") or n.endswith("/base.apk")
           or n.endswith("/base-master.apk") for n in apks):
        return "apks"
    if any("split_config." in n or n.startswith("config.") or "/config." in n
           for n in apks):
        return "apks"
    return "unknown"


def _config_of(entry):
    """split config string from an APK entry name, e.g. config.armeabi_v7a.apk
    -> armeabi_v7a; split_config.xxhdpi.apk -> xxhdpi; splits/base-master.apk
    -> None (it is the base)."""
    base = os.path.basename(entry)
    if base in ("base.apk", "base-master.apk"):
        return None
    if base.startswith("base-") and base[5:-4] in DENSITIES and base.endswith(".apk"):
        return base[5:-4]
    for prefix in ("split_config.", "config.", "split_"):
        if base.startswith(prefix) and base.endswith(".apk"):
            return base[len(prefix):-4]
    return None


def _classify_split(entry):
    """(kind, abi, density, lang) for one APK entry inside a bundle.

    kind: base | abi | density | lang | other. Only the first matching
    dimension is reported; a config can in principle combine dimensions
    (e.g. en-xxhdpi) but the common splits carry one.
    """
    cfg = _config_of(entry)
    if cfg is None:
        return "base", None, None, None
    low = cfg.lower()
    if low in ABI_SPLIT:
        return "abi", ABI_SPLIT[low], None, None
    if low in DENSITIES:
        return "density", None, low, None
    # language: two-letter ISO code, optionally with region (en, en-rUS, pt-rBR)
    parts = low.replace("-", "_").split("_")
    if len(parts) >= 1 and len(parts[0]) == 2 and parts[0].isalpha():
        # not an ABI/density; treat a bare 2-letter code (or code+region) as a lang
        if len(parts) == 1 or (len(parts) == 2 and parts[1].startswith("r")):
            return "lang", None, None, parts[0]
    return "other", None, None, None


def list_splits(path):
    """[{name, kind, abi, density, lang, size}] for every APK in the bundle,
    plus obb: [paths] if the container carries OBB expansion data.

    Raises BundleError if the file is not a recognised bundle, ValueError if
    it is not a ZIP at all.
    """
    kind = detect_bundle(path)
    if kind in ("unknown",):
        raise BundleError("not a recognised bundle or APK: %s" % path)
    if kind == "single":
        return {"kind": kind, "apks": [], "obb": [], "base": None}
    if kind == "aab":
        raise BundleError(
            ".aab (Android App Bundle) needs bundletool + Java to turn into "
            "APKs; Java is not on the TV, so the manager cannot convert it. "
            "Convert it on a PC with bundletool (build-apks) and upload the "
            ".apks instead.")
    with zipfile.ZipFile(path) as z:
        infos = {i.filename: i for i in z.infolist()}
        apks = []
        for name in sorted(infos):
            if not name.endswith(".apk"):
                continue
            k, abi, den, lang = _classify_split(name)
            apks.append({"name": name, "kind": k, "abi": abi, "density": den,
                         "lang": lang, "size": infos[name].file_size})
        obb = sorted(n for n in infos if "/obb/" in n and n.endswith(".obb"))
        base = next((a["name"] for a in apks if a["kind"] == "base"), None)
        # .xapk: the main APK may be named <package>.apk rather than base.apk
        if base is None and kind == "xapk":
            try:
                man = json.loads(z.read("manifest.json").decode("utf-8", "replace"))
                cands = [a["name"] for a in apks
                         if a["name"].endswith(".apk") and "/" not in a["name"]]
                # prefer the one matching the manifest package, else the largest
                pkg = (man.get("package_name") or "")
                base = next((c for c in cands if pkg and pkg in c), None) or (
                    max(cands, key=lambda c: infos[c].file_size) if cands else None)
                if base:
                    for a in apks:
                        if a["name"] == base:
                            a["kind"] = "base"
            except (ValueError, KeyError, UnicodeDecodeError):
                pass
        return {"kind": kind, "apks": apks, "obb": obb, "base": base}


def _has_32bit_libs(zf, apk_entry):
    """True if the APK at apk_entry (inside the open bundle zf) carries
    lib/armeabi-v7a/*.so."""
    try:
        data = zf.read(apk_entry)
    except KeyError:
        return False
    import io
    try:
        with zipfile.ZipFile(io.BytesIO(data)) as inner:
            return any(n.startswith("lib/armeabi-v7a/") and n.endswith(".so")
                       for n in inner.namelist())
    except (ValueError, zipfile.BadZipFile):
        return False


def select_splits(path, density=None, lang=None):
    """Pick the APKs to merge for a 32-bit TV.

    Returns (base_entry, [selected split entries], report dict). The report
    lists what was picked, what was skipped and why, and whether the bundle
    has any 32-bit libraries at all.

    density/lang are preferences for reporting (the v1 merge does not fold
    their resources in); the ABI choice is the one that matters.
    """
    info = list_splits(path)
    kind = info["kind"]
    apks = info["apks"]
    base = info["base"]
    report = {"kind": kind, "base": base, "picked": [], "skipped": [],
              "obb": info["obb"], "has_32bit": False, "warnings": []}
    if base is None:
        raise BundleError("no base APK found in this bundle")
    with zipfile.ZipFile(path) as z:
        base_has_32 = _has_32bit_libs(z, base)
    picked = []
    abi_split = None
    for a in apks:
        if a["name"] == base:
            continue
        if a["kind"] == "abi":
            if a["abi"] == ABI_32:
                if abi_split is None:
                    abi_split = a["name"]
                    picked.append(a["name"])
                else:
                    report["skipped"].append(
                        (a["name"], "duplicate armeabi-v7a split"))
            else:
                report["skipped"].append(
                    (a["name"], "wrong ABI for this TV (%s, 32-bit only)" % a["abi"]))
        elif a["kind"] in ("density", "lang"):
            # v1: resources are not merged, so these are not picked for the
            # file merge; record the preference for the report / future work.
            want = ((a["kind"] == "density" and density and a["density"] == density)
                    or (a["kind"] == "lang" and lang and a["lang"] == lang))
            report["skipped"].append(
                (a["name"], "not merged into primary APK"
                 + (" [preferred]" if want else "")))
        else:
            report["skipped"].append((a["name"], "unrecognised split, ignored"))
    report["has_32bit"] = bool(base_has_32 or abi_split)
    if not report["has_32bit"]:
        raise BundleError(
            "no 32-bit (armeabi-v7a) libraries in this bundle: the base APK "
            "has none and there is no armeabi-v7a split. This bundle is "
            "64-bit only and cannot run on the 32-bit runtime.")
    report["picked"] = picked
    if info["obb"]:
        report["warnings"].append(
            "OBB expansion data present (%d file(s)) but not installed in v1; "
            "the app will run without it" % len(info["obb"]))
    return base, picked, report


# ---------------------------------------------------------------- ZIP merge

def _extra_pad(pad):
    """A well-formed extra-field block of exactly `pad` bytes (pad >= 4):
    tag 0x0000, size pad-4, zero data. Used to push file data to an alignment
    boundary. Returns b"" for pad < 4 (caller rounds up instead)."""
    if pad < 4:
        return b""
    return struct.pack("<HH", 0x0000, pad - 4) + b"\x00" * (pad - 4)


def _aligned_extra(zf_fp_tell, filename, alignment):
    """Extra field bytes so the entry's data starts at a multiple of
    `alignment`. `zf_fp_tell` is the output position before this entry.
    Rounds the padding up to a whole extra-field record when needed."""
    base = zf_fp_tell + 30 + len(filename.encode("utf-8"))
    need = (-base) % alignment
    if need == 0:
        return b""
    if need < 4:
        need += alignment
    return _extra_pad(need)


def density_apk(path, base_path, density="xhdpi"):
    """Return (entry, bytes) for one resource APK, or (None, None).

    Keep compiled resources with their original string pools and IDs. The TV
    launcher uses 320 dpi. Prefer the next higher bucket for equal distances.
    """
    import io
    import apkinfo

    dpi = dict(ldpi=120, mdpi=160, tvdpi=213, hdpi=240, xhdpi=320, xxhdpi=480, xxxhdpi=640)
    target = dpi.get(density, 320)

    def rank(a):
        d = dpi.get(a["density"], 0)
        return (a["density"] != density, abs(d - target), -d)

    choices = [a for a in list_splits(path)["apks"] if a["kind"] == "density"]
    if not choices:
        return None, None
    entry = min(choices, key=rank)["name"]

    def identity(z):
        events, _ = apkinfo.axml(z.read("AndroidManifest.xml"))
        for kind, tag, attrs in events:
            if kind == "start" and tag == "manifest":
                return attrs["package"][2], attrs["versionCode"][1]
        raise BundleError("missing split manifest")

    try:
        with zipfile.ZipFile(path) as bundle:
            data = bundle.read(entry)
        with zipfile.ZipFile(io.BytesIO(data)) as split, zipfile.ZipFile(base_path) as base:
            names = split.namelist()
            if ("resources.arsc" not in names or identity(split) != identity(base)
                    or any(n.lower().endswith((".dex", ".so")) for n in names)):
                raise BundleError("invalid resource split: " + entry)
        return entry, data
    except (zipfile.BadZipFile, KeyError, IndexError, struct.error) as exc:
        raise BundleError("invalid resource split: " + entry) from exc


def merge_to_apk(path, out_path, density=None, lang=None):
    """Merge a bundle into one installable APK (32-bit only).

    Returns (out_path, report). The report is the select_splits() report plus
    merged: {libs: [paths], assets: [paths]} and notes.
    Raises BundleError for unusable bundles, ValueError for a plain single APK
    (nothing to merge -- install it directly).
    """
    kind = detect_bundle(path)
    if kind == "single":
        raise ValueError("not a bundle (single APK); install it directly")
    if kind == "aab":
        # list_splits raises the clear .aab message; keep it as the error
        list_splits(path)
    if kind == "unknown":
        raise BundleError("not a recognised bundle or APK: %s" % path)
    base, picked, report = select_splits(path, density=density, lang=lang)
    merged_libs, merged_assets = [], []
    with zipfile.ZipFile(path) as bundle:
        base_data = bundle.read(base)
        # split APKs to fold in: the picked ABI split(s). Density/lang splits
        # contribute no files in v1 (see module docstring).
        split_datas = {}
        for entry in picked:
            split_datas[entry] = bundle.read(entry)
    import io
    with zipfile.ZipFile(io.BytesIO(base_data)) as base_zf:
        base_infos = {i.filename: i for i in base_zf.infolist()}
        base_entries = [(i.filename, base_zf.read(i.filename),
                         i.compress_type) for i in base_zf.infolist()]
    have = set(base_infos)
    extra_entries = []  # (arcname, data) to add from the splits
    for data in split_datas.values():
        with zipfile.ZipFile(io.BytesIO(data)) as szf:
            for i in szf.infolist():
                n = i.filename
                if n.startswith("lib/armeabi-v7a/") and n.endswith(".so"):
                    if n not in have:
                        extra_entries.append((n, szf.read(n)))
                        merged_libs.append(n)
                        have.add(n)
                elif n.startswith("assets/"):
                    if n not in have:
                        extra_entries.append((n, szf.read(n)))
                        merged_assets.append(n)
                        have.add(n)
                # res/, resources.arsc, AndroidManifest.xml, dex, META-INF/:
                # deliberately not merged (see module docstring).
    # write the merged APK: base entries first (dropping the stale signature),
    # then the merged lib/asset entries. .so files are STORED + 4096-aligned.
    with zipfile.ZipFile(out_path, "w", zipfile.ZIP_DEFLATED) as out:
        for name, data, ctype in base_entries:
            if is_signature_file(name):
                continue  # stale signature: the content changed, drop it
            if name.endswith(".so"):
                info = zipfile.ZipInfo(name)
                info.compress_type = zipfile.ZIP_STORED
                info.external_attr = 0o644 << 16
                info.extra = _aligned_extra(out.fp.tell(), name, 4096)
                out.writestr(info, data)
            else:
                info = zipfile.ZipInfo(name)
                info.compress_type = ctype
                info.external_attr = 0o644 << 16
                info.extra = _aligned_extra(out.fp.tell(), name, 4)
                out.writestr(info, data)
        for name, data in extra_entries:
            info = zipfile.ZipInfo(name)
            if name.endswith(".so"):
                info.compress_type = zipfile.ZIP_STORED
                info.extra = _aligned_extra(out.fp.tell(), name, 4096)
            else:
                info.compress_type = zipfile.ZIP_DEFLATED
                info.extra = _aligned_extra(out.fp.tell(), name, 4)
            info.external_attr = 0o644 << 16
            out.writestr(info, data)
    report["merged"] = {"libs": merged_libs, "assets": merged_assets}
    report["out"] = out_path
    report["out_size"] = os.path.getsize(out_path)
    return out_path, report


def _fmt_report(report):
    lines = ["kind: %s" % report.get("kind"),
             "base: %s" % report.get("base"),
             "picked splits: %s" % (", ".join(report.get("picked") or []) or "-"),
             "has 32-bit libs: %s" % report.get("has_32bit")]
    for name, why in report.get("skipped") or []:
        lines.append("  skipped %s (%s)" % (name, why))
    m = report.get("merged") or {}
    if m:
        lines.append("merged libs: %s" % (", ".join(m.get("libs") or []) or "-"))
        lines.append("merged assets: %d file(s)" % len(m.get("assets") or []))
    for w in report.get("warnings") or []:
        lines.append("warning: %s" % w)
    if report.get("out"):
        lines.append("output: %s (%d bytes)" % (report["out"], report["out_size"]))
    return "\n".join(lines)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("usage: bundleapk.py app.apks [out.apk]", file=sys.stderr)
        sys.exit(2)
    src = sys.argv[1]
    try:
        kind = detect_bundle(src)
        print("detected: %s" % kind)
        if kind == "single":
            print("single APK: nothing to merge, install it directly")
            sys.exit(0)
        out = sys.argv[2] if len(sys.argv) > 2 else (
            os.path.splitext(src)[0] + "-merged.apk")
        _, report = merge_to_apk(src, out)
        print(_fmt_report(report))
    except BundleError as e:
        print("bundleapk: %s" % e, file=sys.stderr)
        sys.exit(1)
    except ValueError as e:
        print("bundleapk: %s" % e, file=sys.stderr)
        sys.exit(1)
