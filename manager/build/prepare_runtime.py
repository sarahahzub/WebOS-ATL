"""Stage the no-root launcher and relocate the unpacked armel runtime."""
import mmap
import os
from pathlib import Path
import sys

BUILD_PREFIX = b"/tmp/atl32"
TV_PREFIX = b"/tmp/atlnr"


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
    app.write_text(launcher(TV_PREFIX.decode()), encoding="utf-8")
    app.chmod(0o755)


if __name__ == "__main__":
    prepare(Path(sys.argv[1]))
