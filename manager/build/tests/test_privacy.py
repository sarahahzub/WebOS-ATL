"""Run the launcher's real storage setup against disposable app folders."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "manager"))
import nrmgr as m

setup = Path(m.__file__).parent / "assets" / "private-state.sh"


def launch(root, ok=True):
    result = subprocess.run(["sh", setup], env=dict(os.environ, R=str(root)),
                            stderr=subprocess.PIPE)
    assert (result.returncode == 0) == ok, result.stderr


with tempfile.TemporaryDirectory() as td:
    root = Path(td)
    m.RUN = m.APPS = td
    m.PIN_FAILS_FILE = str(root / "pin-fails")
    victim = root / "unchanged"
    victim.write_text("fixture")
    for name in ("pin", "pin.tmp", "pin-fails", "pin-fails.tmp"):
        (root / name).symlink_to(victim)
    old = os.umask(0)
    try:
        m._pin_state_save(2, 42)
        assert (root / "pin-fails").read_text() == "2 42"
        assert m.pin() == (root / "pin").read_text()
        for name in ("pin", "pin-fails"):
            assert (root / name).stat().st_mode & 0o777 == 0o600
        assert victim.read_text() == "fixture"
    finally:
        os.umask(old)

    app = m.PREFIX + "fixture"
    script = root / app / "bin/run.sh"
    script.parent.mkdir(parents=True)
    script.write_text('M=$(dirname "$D")/' + m.MANAGER_ID + '\nfixperm() { for t in home data; do :; done; }\n'
                      'HOME="$R/home" ANDROID_APP_DATA_DIR="$R/data"\n')
    assert m.upgrade_launcher_stamp(app)
    assert not m.upgrade_launcher_stamp(app)
    assert "fixperm" not in script.read_text()
    subprocess.run(["sh", "-n", str(script)], check=True)

    # a folder the app cannot write to: the TV says so, the app has no log to say it in
    locked, toast = root / "locked", root / "toast"
    locked.mkdir(mode=0o555)
    r = subprocess.run(["sh", "-c", 'title() { echo Demo; }; toast() { echo "$1" > "$T"; }; . "$0"', setup],
                       env=dict(os.environ, R=str(locked), T=str(toast)), stderr=subprocess.DEVNULL)
    assert r.returncode == 1 and "Demo cannot write to its folder" in toast.read_text()

    for scenario in ("new", "existing", "resume"):
        run = root / scenario
        run.mkdir()
        private = run / "private"
        if scenario != "new":
            if scenario == "resume":
                private.mkdir(mode=0o700)
            data = (private if scenario == "resume" else run) / "data/app.apk_/shared_prefs"
            data.mkdir(parents=True)
            (data / "fixture").write_text("saved")
            art = run / "home/.cache/art/arm"
            art.mkdir(parents=True)
            (art / "test.dex").touch()
            (run / "cbe/user-data").mkdir(parents=True)
            (run / "home/.config").mkdir()
            (run / "home/.cache/other").touch()
        launch(run)
        # First start, ordinary restart, then a firmware permission reset.
        launch(run)
        for directory, subdirs, files in os.walk(run):
            os.chmod(directory, 0o777)
            for name in files:
                item = Path(directory) / name
                if not item.is_symlink():
                    item.chmod(0o777)
        launch(run)
        assert private.stat().st_mode & 0o777 == 0o700
        assert not (run / "data").exists()
        assert (private / "home/.cache/art").samefile(run / "home/.cache/art")
        if scenario != "new":
            assert (private / "data/app.apk_/shared_prefs/fixture").read_text() == "saved"
            assert (run / "cbe/user-data").stat().st_mode & 0o777 == 0o700
            assert (private / "home/.config").is_dir()
            assert (private / "home/.cache/other").is_file()
            assert (art / "test.dex").is_file()

    for name in ("private", "home", "data"):
        run = root / ("bad-" + name)
        run.mkdir()
        (run / name).symlink_to(root)
        launch(run, False)
    run = root / "unsafe"
    (run / "private").mkdir(parents=True)
    (run / "private/.ready").symlink_to(victim)
    launch(run, False)
    assert victim.read_text() == "fixture"
print("Manager PIN and app storage checks passed")
