"""Keep the supported firmware list separate from tested USB jail profiles."""
import sys
from pathlib import Path
from unittest.mock import patch

build = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(build / "manager"))
import jail_config as jail

for release, key in (("4.4.3", "4.4"), ("10.3.2", "10.3"), ("11.2.0", "11.2"),
                     ("12.9", "12.9"), ("4.10", None), ("13.0", None), ("unknown", None), (None, None)):
    assert jail.jail_key(release) == key, release

conf = str(build / "jail_app.conf")
sig = conf + ".sig"
assert jail._jail_pair_ok(conf, sig, "10.3.2")
for release in ("4.4.3", "10.0", "11.2.0", "13.0"):
    assert not jail._jail_pair_ok(conf, sig, release), release
with patch.object(jail, "webos_release", return_value="10.3.2"):
    assert jail.jail_files(build, build / "empty", print) == (conf, sig)
print("Firmware selection and bundled jail configuration passed")
