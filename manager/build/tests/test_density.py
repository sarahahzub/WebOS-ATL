"""Manager density selection and wrapper packaging. No TV or app download required."""
import io
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'manager'))
import nrmgr as m
import bundleapk as bundle


def archive(entries):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, 'w') as z:
        for name, data in entries.items():
            z.writestr(name, data)
    return buf.getvalue()


def manifest(data):
    attrs = {'package': (3, 0, data.decode()), 'versionCode': (16, 214, None)}
    return [('start', 'manifest', attrs)], []


with tempfile.TemporaryDirectory() as td, patch.object(m.apkinfo, 'axml', manifest):
    root = Path(td)
    base = root / 'base.apk'
    base.write_bytes(archive({'AndroidManifest.xml': b'test', 'lib/armeabi-v7a/a.so': b'lib'}))
    outer = root / 'upload.apkm'
    entries = {'base.apk': base.read_bytes()}
    outer.write_bytes(archive(entries))
    assert bundle.density_apk(outer, base) == (None, None)
    resources = {'AndroidManifest.xml': b'test', 'resources.arsc': b'table', 'res/a.png': b'image'}
    valid = archive(resources)
    entries['splits/base-xxhdpi.apk'] = valid
    outer.write_bytes(archive(entries))
    assert bundle.density_apk(outer, base) == ('splits/base-xxhdpi.apk', valid)
    entry = 'split_config.xhdpi.apk'
    entries[entry] = valid
    outer.write_bytes(archive(entries))
    assert bundle.density_apk(outer, base) == (entry, valid)
    for bad in ({'AndroidManifest.xml': b'other'}, {'classes.dex': b'code'}, {'lib/x/a.so': b'lib'}):
        entries[entry] = archive({**resources, **bad})
        outer.write_bytes(archive(entries))
        try:
            bundle.density_apk(outer, base)
        except bundle.BundleError:
            continue
        raise AssertionError('invalid split accepted')

    # Read the generated wrapper, including the default single-APK path.
    with patch.object(m, 'jail_files', return_value=(None, 'fixture')), patch.object(m, 'log'):
        for tv, data in ((False, None), (False, valid), (True, None), (True, valid)):
            ipk = root / 'test.ipk'
            m.build_ipk('test', 'Test', base, b'', 'test', tv, ipk, resources=data)
            ar = ipk.read_bytes()
            pos = ar.index(b'data.tar.gz')
            with tarfile.open(fileobj=io.BytesIO(ar[pos + 60:]), mode='r:gz') as tar:
                app = './usr/palm/applications/test/'
                assert (app + 'density.apk' in tar.getnames()) == bool(data)
                conf = tar.extractfile(app + 'apk.conf').read()
                assert (b'DENSITY_SPLIT=1' in conf) == bool(data)
                if data:
                    assert tar.extractfile(app + 'density.apk').read() == valid

                # Exercise the actual shell argument expansion, including paths with spaces.
                folder = root / 'tv app'
                folder.mkdir(exist_ok=True)
                (folder / 'apk.conf').write_bytes(conf)
                script = tar.extractfile(app + 'bin/run.sh').read().decode()
                start = script.index('# ATL accepts multiple APKs')
                args = script[script.index('sh "$M/rt/AppRun"', start):].split(' >>', 1)[0]
                probe = script[start:script.index('GT0=', start)] + args + '\nwait\n'
                (root / 'rt').mkdir(exist_ok=True)
                (root / 'rt/AppRun').write_text(
                    'echo "${ATL_FORCE_FULLSCREEN:-0} ${ATL_DISABLE_WINDOW_DECORATIONS:-0}"\n'
                    'printf "%s\\n" "$@"\n')
                result = subprocess.check_output(['sh', '-c', probe], text=True,
                                                 env={'D': str(folder), 'M': td, 'PATH': '/usr/bin:/bin'})
                expected = ['1 1', '-w', '1920', '-h', '1080'] if tv else ['0 0']
                expected.append(str(folder / 'app.apk'))
                if data:
                    expected.append(str(folder / 'density.apk'))
                assert result.splitlines() == expected, result
    # Reinstall builds the installed density split into the new IPK again; apps without one get none.
    m.APPS, m.WORK = td, str(root / 'work')
    got = []
    with patch.object(m, 'app_usb_state', return_value=(False, True, None)), \
         patch.object(m, 'install_apk', lambda apk, src, resources=None: got.append(resources) or (True, 'ok')):
        for appid, conf, split in ((m.PREFIX + 'split', 'PKG=a\nDENSITY_SPLIT=1\n', valid),
                                   (m.PREFIX + 'plain', 'PKG=b\n', None),
                                   (m.PREFIX + 'gone', 'PKG=c\nDENSITY_SPLIT=1\n', None)):
            d = root / appid
            (d / 'run').mkdir(parents=True)
            (d / 'app.apk').write_bytes(base.read_bytes())
            (d / 'apk.conf').write_text(conf)
            if appid.endswith('split'):
                (d / 'density.apk').write_bytes(split)
            assert m.rebuild_app(appid)[0]
            assert got.pop() == split, appid
print('Density split checks passed')
