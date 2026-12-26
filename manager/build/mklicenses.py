#!/usr/bin/env python3
"""mklicenses.py: generate licenses/ for a release IPK from the runtime build.

Reads the exact component versions from the runtime build (runtime-build/build/32/pins.env
and packages.lock in the tree), the licence texts from the build container's
Debian /usr/share/common-licenses and /usr/share/doc/<pkg>/copyright files, our
GPL-3.0 from the repo LICENSE, and the Python PSF licence from the bundled
python3 itself. Nothing is hand-written: every text is copied verbatim from one
of those sources, and SOURCES names the version and the source of each.

Usage:
  mklicenses.py --root TREE --stage OUT/licenses --variant nonroot
                --py3 STAGED_PY3 --nanosvg LICENSE.txt [--container atl32-build] [--runtime-sqfs FILE]

TREE is the repository top (LICENSE, runtime-build/). FFmpeg here is the decoder-only LGPL build.
"""
import argparse
import hashlib
import os
import subprocess
import sys

# (component, licence, debian packages, upstream, variants, pins.env key or None)
COMPONENTS = [
    ("ATL WebOS (this project)", "GPL-3.0", [], "https://github.com/sarahahzub/WebOS-ATL", "all", None),
    ("ATL upstream", "GPL-3.0", [], "pinned by ATL_REV in runtime-build/build/32/pins.env", "all", "ATL_REV"),
    ("ART (Android Runtime)", "Apache-2.0", [], "https://android.googlesource.com/platform/art", "all", "ART_REV"),
    ("Bionic libc", "BSD", [], "https://android.googlesource.com/platform/bionic", "all", "BIONIC_REV"),
    ("glibc", "LGPL-2.1-or-later", ["libc6"], "https://www.gnu.org/software/libc/", "all", None),
    ("GTK 4", "LGPL-2.1-or-later", ["libgtk-4-1"], "https://www.gtk.org/", "all", None),
    ("GLib", "LGPL-2.1-or-later", ["libglib2.0-0t64"], "https://www.gtk.org/", "all", None),
    ("FFmpeg", "LGPL-2.1-or-later (decoder-only own build; no GPL encoders)",
     ["libavcodec61", "libavutil59"], "https://ffmpeg.org/", "all", None),
    ("nanosvg", "zlib", [], "https://github.com/memononen/nanosvg", "all", None),
    ("Python", "PSF-2.0", ["python3.13"], "https://www.python.org/", "all", None),
    ("OpenSSL", "Apache-2.0", ["libssl3t64"], "https://www.openssl.org/", "all", None),
    ("ICU", "ICU licence", ["libicu76"], "https://icu.unicode.org/", "all", None),
    ("flite", "flite licence (BSD-like)", ["libflite1"], "http://www.speech.cs.cmu.edu/flite/", "full", None),
    ("GCC runtime (libstdc++, libgcc_s)", "GPL-3.0 with GCC Runtime Library Exception",
     ["libstdc++6", "libgcc-s1"], "https://gcc.gnu.org/", "all", None),
    ("Mesa", "MIT", ["libgl1-mesa-dri", "mesa-libgallium"], "https://www.mesa3d.org/", "full", None),
    ("LLVM", "Apache-2.0 with LLVM exception", ["libllvm19"], "https://llvm.org/", "full", None),
    ("WebKitGTK", "LGPL-2.1 + BSD", ["libwebkitgtk-6.0-4", "libjavascriptcoregtk-6.0-1"],
     "https://webkitgtk.org/", "full", None),
    ("GStreamer", "LGPL-2.0-or-later", ["libgstreamer1.0-0"], "https://gstreamer.freedesktop.org/", "full", None),
]

# components built here, not taken from Debian (their Debian copyright files only supply the licence text)
OWN_BUILDS = {"FFmpeg": "own build of 7.1.5 from source: decoders only, and libavformat with the players' demuxers (runtime-build/build/32/ffmpeg/)",
              "nanosvg": "compiled into gdk-pixbuf's SVG module (runtime-build/build/32/svgloader/)"}

# licence text file -> source in the build container's /usr/share/common-licenses
COMMON_TEXTS = [
    ("LGPL-2.1.txt", "LGPL-2.1"),
    ("LGPL-3.0.txt", "LGPL-3"),
    ("Apache-2.0.txt", "Apache-2.0"),
    ("BSD.txt", "BSD"),
]


def fail(msg):
    print("mklicenses.py: %s" % msg, file=sys.stderr)
    sys.exit(1)


def docker_cat(container, path):
    r = subprocess.run(["docker", "exec", container, "cat", path],
                       capture_output=True)
    if r.returncode != 0:
        return None
    return r.stdout


def read_file(path):
    with open(path, "rb") as f:
        return f.read()


def parse_kv(path, sep="="):
    out = {}
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            if sep in line:
                k, v = line.split(sep, 1)
                out[k.strip()] = v.strip()
    return out


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for c in iter(lambda: f.read(1 << 20), b""):
            h.update(c)
    return h.hexdigest()


def generate(root, stage, variant, py3, container, runtime_sqfs, nanosvg):
    if variant != "nonroot":
        fail("unknown variant %r" % variant)
    lic = os.path.join(root, "LICENSE")
    if not os.path.isfile(lic):
        fail("no %s (repo LICENSE)" % lic)
    ci = os.path.join(root, "runtime-build", "build", "32")  # the CI build of the runtime
    pins_p = os.path.join(ci, "pins.env")
    lock_p = os.path.join(ci, "packages.lock")
    for p in (pins_p, lock_p):
        if not os.path.isfile(p):
            fail("no %s" % p)
    pins = parse_kv(pins_p)
    lock = parse_kv(lock_p)
    py3lic = os.path.join(py3, "lib", "python3.13", "LICENSE.txt")
    if not os.path.isfile(py3lic):
        fail("no bundled python licence: %s" % py3lic)

    os.makedirs(os.path.join(stage, "debian"), exist_ok=True)
    written = []

    def write(rel, data):
        p = os.path.join(stage, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(data)
        os.chmod(p, 0o644)
        written.append(rel)

    # Licence texts: verbatim from the build container's common-licenses.
    for out_name, common_name in COMMON_TEXTS:
        data = docker_cat(container, "/usr/share/common-licenses/" + common_name)
        if data is None:
            fail("container %s has no /usr/share/common-licenses/%s" % (container, common_name))
        write(out_name, data)
    # Our GPL-3.0 (covers this project and ATL upstream, both GPL-3.0).
    write("GPL-3.0.txt", read_file(lic))
    # Python PSF licence, from the bundled python3 itself.
    write("Python-PSF.txt", read_file(py3lic))
    # nanosvg's, from the source the build fetched
    write("nanosvg.txt", read_file(nanosvg))
    # Verbatim copies: the source pointer for the exact versions.
    write("pins.env", read_file(pins_p))
    write("packages.lock", read_file(lock_p))

    # Debian copyright files for the shipped components (variant-aware).
    shipped = []
    skipped = []
    for name, licence, pkgs, url, variants, pin_key in COMPONENTS:
        if variants == "full" and variant == "nonroot":
            skipped.append(name)
            continue
        shipped.append((name, licence, pkgs, url, pin_key))
        for pkg in pkgs:
            data = docker_cat(container, "/usr/share/doc/%s/copyright" % pkg)
            if data is None:
                fail("container %s has no /usr/share/doc/%s/copyright" % (container, pkg))
            write("debian/%s.copyright" % pkg, data)

    lines = []
    lines.append("ATL WebOS — licence notices")
    lines.append("Generated by manager/build/mklicenses.py")
    lines.append("from the runtime build: runtime-build/build/32/pins.env + packages.lock, the repo")
    lines.append("LICENSE, the build container's Debian copyright files, and the bundled")
    lines.append("python3's own LICENSE.txt. No text here is hand-written.")
    lines.append("")
    lines.append("Variant: %s" % variant)
    if runtime_sqfs:
        lines.append("Runtime: %s sha256 %s" % (os.path.basename(runtime_sqfs), sha256(runtime_sqfs)))
    lines.append("")
    lines.append("Components shipped in this IPK (the no-root IPK has no Mesa/LLVM/WebKitGTK/")
    lines.append("GStreamer: WebViews use the TV's own web engine; rooted installs the runtime .sqfs):")
    lines.append("")
    for name, licence, pkgs, url, pin_key in shipped:
        vers = []
        for pkg in pkgs:
            if pkg in lock:
                vers.append("%s=%s" % (pkg, lock[pkg]))
        if pin_key and pin_key in pins:
            vers.append("%s=%s" % (pin_key, pins[pin_key]))
        if name in OWN_BUILDS:
            vers = [OWN_BUILDS[name]]
        v = "; ".join(vers) if vers else ("repo LICENSE (GPL-3.0)" if not pkgs and not pin_key else "version not recorded")
        lines.append("- %s: %s (%s) — %s" % (name, licence, v, url))
    if skipped:
        lines.append("")
        lines.append("Not shipped in this IPK: %s" % ", ".join(skipped))
    lines.append("")
    lines.append("Full licence texts: GPL-3.0.txt, LGPL-2.1.txt, LGPL-3.0.txt, Apache-2.0.txt,")
    lines.append("BSD.txt, Python-PSF.txt, nanosvg.txt. Per-package Debian copyright files (which quote")
    lines.append("the full licence text for that package, e.g. the MIT text for Mesa and the")
    lines.append("Apache-2.0 with LLVM exception for LLVM): debian/<package>.copyright.")
    lines.append("FFmpeg note: the FFmpeg libraries are a decoder-only own build")
    lines.append("(FFmpeg 7.1.5, LGPL-2.1-or-later); no GPL encoders are linked.")
    lines.append("Source for the exact versions: pins.env + packages.lock in this directory.")
    write("SOURCES", ("\n".join(lines) + "\n").encode())

    readme = (
        "Licence notices for this ATL WebOS IPK.\n"
        "\n"
        "SOURCES lists every component shipped in this IPK with its version,\n"
        "licence and upstream source. The full licence texts are the *.txt files\n"
        "here; debian/<package>.copyright are the verbatim Debian copyright files\n"
        "for the exact package versions in packages.lock, and pins.env +\n"
        "packages.lock pin the exact runtime sources.\n"
        "\n"
        "This project and ATL upstream are GPL-3.0 (see GPL-3.0.txt, from the repo\n"
        "LICENSE). ART/AOSP code is Apache-2.0. The FFmpeg libraries in this\n"
        "build are LGPL-2.1-or-later (decoder-only own build, no GPL encoders).\n"
    )
    write("README", readme.encode())
    for rel in sorted(written):
        print("licenses/%s" % rel)
    return written


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--root", required=True, help="tree root (LICENSE; the pins come from ../runtime-build/build/32/)")
    p.add_argument("--stage", required=True, help="output licenses/ directory")
    p.add_argument("--variant", required=True, choices=["nonroot"])
    p.add_argument("--py3", required=True, help="staged bundled python3 tree")
    p.add_argument("--nanosvg", required=True, help="nanosvg's LICENSE.txt")
    p.add_argument("--container", default="atl32-build")
    p.add_argument("--runtime-sqfs", default=None)
    a = p.parse_args()
    generate(a.root, a.stage, a.variant, a.py3, a.container, a.runtime_sqfs, a.nanosvg)


if __name__ == "__main__":
    main()
