"""Stage the no-root launcher and relocate the unpacked armel runtime."""
import mmap
import os
from pathlib import Path
import re
import sys

BUILD_PREFIX = b"/tmp/atl32"
TV_PREFIX = b"/tmp/atlnr"
# A kernel before 3.17 has no getrandom(). glibc's arc4random and OpenSSL then open /dev/random, only to wait until the
# kernel's generator is ready, and read /dev/urandom. The sandbox of webOS 3 offers /dev/urandom alone: glibc ended
# every program at its first XML file (expat's hash key; "cannot get entropy for arc4random") and OpenSSL refused
# every connection. Apps start long after the generator is ready, so the wait gets a device that is always readable.
# Newer kernels never come this way.
WAITING = ("libc.so.6", "libcrypto.so.3")
RANDOM_WAIT = b"\0/dev/random\0"
READY = b"\0/dev/null\0\0\0"
# GTK exports a texture it has rendered as a dmabuf where the driver offers it. LG's PowerVR driver of webOS 7
# (1.15) offers it, but asked for the memory layout of an image made from a texture it reads a null pointer: the
# app ended with its first frame, when the start picture's check has the window rendered to a texture, or with the first
# frame of an OpenGL view. GTK now looks for a name no driver has and hands the texture on as it is, as it does with
# every driver without the extension (Mali).
EXPORT = b"\0EGL_MESA_image_dma_buf_export\0"
NO_EXPORT = b"\0EGL_NONE_image_dma_buf_export\0"
# LG's PowerVR driver of webOS 3 (1.6) cannot compute a constant shift of an unsigned by a signed number: it refuses the
# whole program without a reason. Every OpenGL program of GTK has "1u << 2", so nothing was drawn and the window showed
# what was in the memory before. "1u<<2u" is the same number, and as long.
SHIFT = re.compile(rb"\(1u << (\d+)\)")
UNSIGNED_SHIFT = rb"(1u<<\1u )"


def relocate(path):
    # Offsets in compiled files must stay intact. The boot image is rebuilt
    # separately. Map large libraries instead of allocating two full copies.
    if path.is_symlink() or path.name == "boot.oat" or not path.is_file():
        return
    with path.open("rb") as f:
        if not os.fstat(f.fileno()).st_size:
            return
        with mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as data:
            pos = data.find(BUILD_PREFIX)
            if pos == -1:
                return
            with path.open("r+b", buffering=0) as out:
                while pos != -1:
                    out.seek(pos)
                    if out.write(TV_PREFIX) != len(TV_PREFIX):
                        raise OSError(f"Short write relocating {path}")
                    pos = data.find(BUILD_PREFIX, pos + len(BUILD_PREFIX))


def replace_once(path, old, new):
    data = path.read_bytes()
    if data.count(old) != 1 or len(old) != len(new):
        raise ValueError(f"Expected {old} once in {path}")
    path.write_bytes(data.replace(old, new))


def shift_by_unsigned(path):
    data, count = SHIFT.subn(UNSIGNED_SHIFT, path.read_bytes())
    if not count or re.search(rb"\d+u *(<<|>>) *\d+\b", data):
        raise ValueError(f"Expected GTK's OpenGL programs in {path}")
    path.write_bytes(data)


def skip_random_wait(libraries):
    for name in WAITING:
        replace_once(libraries / name, RANDOM_WAIT, READY)


def launcher(prefix):
    template = Path(__file__).with_name("AppRun.in").read_text(encoding="utf-8")
    if "@PREFIX@" not in template:
        raise ValueError("AppRun template lacks the runtime prefix")
    return template.replace("@PREFIX@", str(prefix))


def prepare(root):
    if len(BUILD_PREFIX) != len(TV_PREFIX):
        raise ValueError("Runtime prefixes must have equal byte lengths")
    app = root / "AppRun"
    if app.is_symlink() or not app.is_file() or not (root / "atl").is_dir():
        raise ValueError("Expected an unpacked ATL runtime with AppRun")
    for directory, _, files in os.walk(root):
        for name in files:
            path = Path(directory, name)
            if path != app:
                relocate(path)
    skip_random_wait(root / "atl/sys/lib")
    gtk = root / "atl/sys/lib/libgtk-4.so.1"
    replace_once(gtk, EXPORT, NO_EXPORT)
    shift_by_unsigned(gtk)
    app.write_text(launcher(TV_PREFIX.decode()), encoding="utf-8")
    app.chmod(0o755)


if __name__ == "__main__":
    # prepare_runtime.py ROOT, or prepare_runtime.py random-wait DIR for the libraries of the bundled Python
    if sys.argv[1] == "random-wait":
        skip_random_wait(Path(sys.argv[2]))
    else:
        prepare(Path(sys.argv[1]))
