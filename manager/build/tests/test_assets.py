"""Keep the single-file TV entry point equivalent to the editable sources."""
from pathlib import Path
import sys

build = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(build), str(build / "manager")]
import embed_assets
import nrmgr

packed = {"__name__": "packed", "__file__": "/test/bin/nrmgr.py"}
exec(embed_assets.embed(build / "manager"), packed)
for name in ("RUN_SH", "LOGIN", "CSS", "PAGE"):
    assert packed[name] == getattr(nrmgr, name), name
assert "_asset" not in packed
assert "@SCRIPT@" not in packed["PAGE"]
print("PASS: launcher, login and manager assets match the packaged manager")
