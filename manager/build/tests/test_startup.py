"""Test profile preparation, rollback and launcher updates with no device or app data."""
import sys, struct, tempfile, zipfile, zlib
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
    for a, b in m.INPUT_RUN + m.SOCKET_RUN:
        assert b in old
        old = old.replace(b, a)
    for part, text in zip(m.GPU_PARTS, (b'[ -f "$R/gpu-off" ] && GPUENV=ATL_GPU_WL=0\n', b'( while sleep 60; do trim; done ) &',
                                        b'# a crash or failure within a minute on the GPU\n: > "$R/gpu-off"\n')):
        old, n = m.re.subn(part, lambda _m: text, old)
        assert n == 1
    assert old.count(m.WAIT_RUN) == 1
    old = old.replace(m.WAIT_RUN, b'')
    # A launcher from before DRM support: previous general.conf line, no active.conf/DRMENV/libgmp.
    assert m.GENERAL_RUN[1] in old
    old = old.replace(m.GENERAL_RUN[1], m.GENERAL_RUN_PREV, 1)
    old = old.replace(b") | tr '\\n' ' ' )\n", b") | tr '\\n' ' ')\n", 1)
    assert m.DRM_STORAGE_RUN in old and m.DRM_GMP_RUN in old
    old = old.replace(m.DRM_STORAGE_RUN, b'', 1).replace(m.DRM_GMP_RUN, b'', 1)
    for before, now in m.DRM_ENV_RUN:
        assert now in old
        old = old.replace(now, before, 1)
    assert old != m.RUN_SH.encode()
    launcher.write_bytes(old)
    assert m.upgrade_launcher_stamp(app) and launcher.read_bytes() == m.RUN_SH.encode()
    assert not m.upgrade_launcher_stamp(app)
    # even older launcher: no general.conf line either; both upgrades together must produce RUN_SH.
    pre_general = old.replace(m.GENERAL_RUN_PREV, m.GENERAL_RUN[0], 1)
    launcher.write_bytes(pre_general)
    assert m.upgrade_launcher_stamp(app) and launcher.read_bytes() == m.RUN_SH.encode()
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
    real, ram = open, []
    m.open = lambda f, *a, **k: real(ram[0], *a, **k) if f == '/proc/meminfo' else real(f, *a, **k)
    for kb, mode in ((2296900, 'speed'), (1200000, 'normal')):  # nothing chosen: by the TV's RAM
        ram[:] = [d / 'meminfo']
        ram[0].write_text('MemTotal: %d kB\n' % kb)
        assert m.startup_mode(app) == mode
    del m.open
    assert m.set_startup(app, 'speed')[0]
    assert m.startup_mode(app) == 'speed'
    assert m.read_settings(app)['STARTUP'] == 'speed'
    m._dex2oat = lambda *args: False
    assert not m.set_startup(app, 'normal')[0]
    assert (cache / m._art_name(str(apk), 'dex')).read_bytes() == out
    m._dex2oat = compile_app
    assert m.set_startup(app, 'normal')[0]
    assert (cache / m._art_name(str(apk), 'dex')).read_bytes() == profile
    off, failed = d / 'run/gpu-off', d / 'run/gpu-failed'
    off.touch()
    failed.touch()
    assert m.set_settings(app, skia='on')[0] and off.exists() and failed.exists()
    assert m.set_settings(app, skia='gpu') == (True, "GPU drawing will retry on the next launch")
    assert not off.exists() and not failed.exists()
    assert m.read_settings(app)['SKIA'] == 'gpu'
    assert m.set_settings(app, buffers='small')[0]
    assert m.read_settings(app)['ENV_ATL_SKIA_MALLOC'] == '0'
    assert m.set_settings(app, buffers='auto')[0]
    assert 'ENV_ATL_SKIA_MALLOC' not in m.read_settings(app)
print('Startup and launcher checks passed')
