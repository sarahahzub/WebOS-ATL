#!/usr/bin/env python3
"""Host tests for the DRM provider cut-out Java classes, compiled from the patch set."""
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[2]
PATCHES = ROOT / "runtime-build/patchset/atl"

CUTOUT_SOURCES = [
    "src/api-impl/android/media/AtlMediaCodecCrypto.java",
    "src/api-impl/android/atl/drm/DrmBackend.java",
    "src/api-impl/android/atl/drm/DrmCapabilities.java",
    "src/api-impl/android/atl/drm/AtlDrmException.java",
    "src/api-impl/android/atl/drm/NativeDrmBackend.java",
]

LIFECYCLE_SOURCES = [
    "src/api-impl/android/media/MediaDrm.java",
    "src/api-impl/android/media/MediaCrypto.java",
    "src/api-impl/android/media/AtlAes.java",
    "src/api-impl/android/media/AtlClearKey.java",
    "src/api-impl/android/media/AtlClearKeyBackend.java",
    "src/api-impl/android/media/AtlStubDrmBackend.java",
    "src/api-impl/android/atl/drm/AtlDrmManager.java",
    "src/api-impl/android/atl/drm/DrmBackend.java",
    "src/api-impl/android/atl/drm/DrmCapabilities.java",
    "src/api-impl/android/atl/drm/AtlDrmException.java",
    "src/api-impl/android/atl/drm/NativeDrmBackend.java",
]


def extract(dest, sources):
    subprocess.run(["git", "init", "-q", str(dest)], check=True)
    # MediaCrypto exists in the pinned upstream tree before 0910 edits it; patches that only
    # create new files need no base copy.
    base_crypto = dest / "src/api-impl/android/media/MediaCrypto.java"
    base_crypto.parent.mkdir(parents=True, exist_ok=True)
    base_crypto.write_text("package android.media;\n\npublic class MediaCrypto {\n}\n", encoding="utf-8")
    for patch in sorted(PATCHES.glob("*.patch")):
        text = patch.read_text(encoding="utf-8", errors="replace")
        present = [name for name in sources if ("+++ b/" + name) in text]
        if not present:
            continue
        args = ["git", "-C", str(dest), "apply", "--whitespace=nowarn"]
        for name in present:
            args += ["--include", name]
        subprocess.run(args + [str(patch)], check=True)


def compile_group(root, name, sources, tests, skip_fixture=(), env=None):
    base = root / name
    work = base / "work"
    src = base / "src"
    out = base / "out"
    work.mkdir(parents=True)
    extract(work, sources)
    shutil.copytree(HERE / "fixtures", src, dirs_exist_ok=True)
    for rel in skip_fixture:
        (src / rel).unlink()
    for name_in_patch in sources:
        rel = name_in_patch[len("src/api-impl/"):].replace(
            "android/atl/", "android/atl/")
        dst = src / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(work / name_in_patch, dst)
    for test, package in tests:
        dst = src / package.replace(".", "/") / test
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(HERE / test, dst)
    files = sorted(str(p) for p in src.rglob("*.java"))
    out.mkdir()
    subprocess.run(["javac", "-nowarn", "-d", str(out)] + files, check=True)
    run_env = dict(os.environ)
    if env:
        run_env.update(env)
    for test, package in tests:
        subprocess.run(["java", "-ea", "-cp", str(out), package + "." + test[:-5]],
                       check=True, env=run_env)


def main():
    with tempfile.TemporaryDirectory(prefix="drm-cutout-test-") as td:
        root = pathlib.Path(td)
        compile_group(root, "cutout", CUTOUT_SOURCES, [
            ("DrmCutoutTest.java", "android.media"),
            ("DrmSelectionTest.java", "android.atl.drm"),
        ])
        compile_group(root, "lifecycle", LIFECYCLE_SOURCES, [
            ("DrmLifecycleTest.java", "android.atl.drm"),
            ("DrmOwnershipTest.java", "android.media"),
        ], skip_fixture=("android/media/MediaCrypto.java", "android/media/AtlClearKey.java"),
            env={"ATL_DRM_PROVIDER": "/test/plugin.so"})
    return 0


if __name__ == "__main__":
    sys.exit(main())
