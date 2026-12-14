"""Test profile preparation, rollback and launcher updates with no device or app data."""
import os, sys, struct, tempfile, zipfile, zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'manager'))
import nrmgr as m

with tempfile.TemporaryDirectory() as td:
    m.APPS = m.RUN = m.WORK = td
    app = m.PREFIX + "test"
    d = Path(td) / app
    cache = d / m.ART_CACHE
    cache.mkdir(parents=True)
    (d / "bin").mkdir()
    launcher = d / "bin/run.sh"
    old = m.RUN_SH.encode()
    for a, b in m.INPUT_RUN:
        assert b in old
        old = old.replace(b, a)
    launcher.write_bytes(old)
    assert m.upgrade_launcher_stamp(app) and launcher.read_bytes() == m.RUN_SH.encode()
    assert not m.upgrade_launcher_stamp(app)
    raw = b''
    apk = d / 'app.apk'
    with zipfile.ZipFile(apk, 'w') as z:
        for name in [b'classes.dex', b'classes2.dex']:
            z.writestr(name.decode(), name)
            raw += struct.pack('<HHIII', len(name), 0, 0, zlib.crc32(name), 0) + name
        pack = zlib.compress(raw)
        profile = b'pro\x00010\x00' + struct.pack('<BII', 2, len(raw), len(pack)) + pack
        z.writestr('assets/dexopt/baseline.prof', profile)
        assert m._profile_for_app(profile[:-1], z) == profile[:-1]
        out = m._profile_for_app(profile, z)
        assert b'app.apk!classes2.dex' in zlib.decompress(out[17:])
        assert m._profile_for_app(out, z) == out
    m._atlnr_ours = lambda: True
    m.free_mb = lambda: 200
    m.prep_stamp = lambda: 'test'
    (cache / '.atl-prep').write_text('test')
    def compile_app(apk, tmp, prof):
        data = Path(prof).read_bytes()
        for ext in ['dex', 'vdex']:
            (Path(tmp) / m._art_name(apk, ext)).write_bytes(data)
        return True
    m._dex2oat = compile_app
    assert m.set_startup(app, 'speed')[0]
    assert m.read_settings(app)['STARTUP'] == 'speed'
    m._dex2oat = lambda *args: False
    assert not m.set_startup(app, 'normal')[0]
    assert (cache / m._art_name(str(apk), 'dex')).read_bytes() == out
    m._dex2oat = compile_app
    assert m.set_startup(app, 'normal')[0]
    assert (cache / m._art_name(str(apk), 'dex')).read_bytes() == profile
    off = d / 'run/gpu-off'
    off.touch()
    assert m.set_settings(app, skia='on')[0] and off.exists()
    assert m.set_settings(app, skia='gpu')[0] and not off.exists()
    assert m.read_settings(app)['SKIA'] == 'gpu'
    assert m.set_settings(app, buffers='small')[0]
    assert m.read_settings(app)['ENV_ATL_SKIA_MALLOC'] == '0'
    assert m.set_settings(app, buffers='auto')[0]
    assert 'ENV_ATL_SKIA_MALLOC' not in m.read_settings(app)
print('Startup and launcher checks passed')
