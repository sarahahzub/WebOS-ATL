# SPDX-License-Identifier: GPL-3.0-only
"""Test the ATL manager, inventory and display before/after patch 1979."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if len(sys.argv) != 2:
    raise SystemExit("Pass the ATL source tree before patch 1979")
here = Path(__file__).resolve().parent
patch = here.parents[1] / "patchset/atl/1979-display-lookup.patch"
source = Path("src/api-impl/android")
root = Path(sys.argv[1]) / source
stubs = {
    "Handler": "package android.os; public class Handler {}",
    "ArrayMap": "package android.util; public class ArrayMap<K,V> extends java.util.HashMap<K,V> {}",
    "SparseArray": "package android.util; public class SparseArray<V> extends java.util.HashMap<Integer,V> {}",
    "DisplayInfo": "package android.view; public class DisplayInfo {}",
    "Point": "package android.graphics; public class Point {public void set(int x,int y){}}",
    "Rect": "package android.graphics; public class Rect {public void set(int l,int t,int w,int h){}}",
    "DisplayCutout": "package android.view; class DisplayCutout {public static final DisplayCutout NO_CUTOUT=null;}",
    "AtlHwCaps": "package android.media; public class AtlHwCaps {public static int[] displayHdrTypes(){return new int[0];}public static boolean uhd(){return false;}}",
}
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    for name, body in stubs.items():
        (work / (name + ".java")).write_bytes(body.encode())
    relative = Path("hardware/display/DisplayManager.java")
    manager = work / source / relative
    manager.parent.mkdir(parents=True)
    before = (root / relative).read_text(encoding="utf-8")
    manager.write_bytes(before.encode())
    apply = ["git", "-c", "core.autocrlf=false", "apply", "--whitespace=error-all"]
    sp.run([*apply, "--check", patch], cwd=work, check=True)
    for stage in ("baseline", "fixed", "restored"):
        if stage != "baseline":
            flags = ["--reverse"] if stage == "restored" else []
            sp.run([*apply, *flags, patch], cwd=work, check=True)
        if stage == "restored":
            assert manager.read_bytes() == before.encode()
            break
        classes = work / stage
        classes.mkdir()
        sp.run(["javac", "--release", "8", "-nowarn", "-encoding", "UTF-8", "-d", classes,
                manager, root / "hardware/display/DisplayManagerGlobal.java", root / "view/Display.java",
                root / "util/DisplayMetrics.java", here / "LookupTest.java", *work.glob("*.java")], check=True)
        sp.run(["java", "-ea", "-cp", classes, "LookupTest", stage], check=True)
    print("PASS lookup rollback")
