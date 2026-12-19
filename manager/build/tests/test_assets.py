"""Check the actual IPK staging step without importing from the source tree."""
from pathlib import Path
import subprocess
import sys
import tempfile

build = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(build / "manager"))
import manager_assets as assets

with tempfile.TemporaryDirectory() as td:
    dest = Path(td, "bin")
    subprocess.run(["sh", build / "stage-manager.sh", dest], check=True)
    for name in ("RUN_SH", "LOGIN", "CSS", "PAGE"):
        actual = subprocess.check_output(
            [sys.executable, "-B", "-c", f"import nrmgr; print(nrmgr.{name}, end='')"], cwd=dest)
        assert actual == getattr(assets, name).encode(), name

assert "@SCRIPT@" not in assets.PAGE
assert "@MANAGER@" in assets.RUN_SH
subprocess.run(["sh", "-n"], input=assets.RUN_SH, text=True, check=True)
print("Staged launcher, login and manager assets verified")
