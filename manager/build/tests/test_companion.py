"""No webOS required. Test the manager's install paths with disposable USB links."""
import sys
import tempfile
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'manager'))
import nrmgr as m

with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp)
    m.APPS=str(root/'apps')
    m.COMPANION=str(root/'usb')
    m.WORK=str(root/'work')
    m.RUN=str(root/'run')
    m.status=lambda message:None
    m.runtime_available=lambda:True
    name=m.app_id_for('test.app')
    pkg=Path(m.APPS)/name
    pkg.mkdir(parents=True)
    (pkg/'apk.conf').write_text('PKG=test.app\n')
    usb=root/'usb'
    source=root/'upload.apk'
    source.write_bytes(b'new')
    live=usb/'apps'/name/'payload'/'app.apk'
    live.parent.mkdir(parents=True)
    live.write_bytes(b'old')
    (pkg/'app.apk').symlink_to(live)
    assert m.helper_moved(name)
    # ART creates its own cache with no manager stamp on first USB launch.
    # The manager cannot prepare a replacement from a symlinked APK.
    cache=pkg/m.ART_CACHE
    cache.mkdir(parents=True)
    (cache/'classes.vdex').write_bytes(b'app-generated')
    def refresh():
        with patch.object(m,'installed',return_value=[{'id':name}]), \
             patch.object(m,'upgrade_app_helpers',return_value=[]), \
             patch.object(m,'_atlnr_ours',return_value=True), \
             patch.object(m.time,'sleep'), patch.object(m,'log'):
            m.refresh_stale_caches()
    refresh()
    assert (cache/'classes.vdex').read_bytes()==b'app-generated'
    assert not (cache/'.atl-prep').exists()
    assert not m.move_app_to_internal(name)[0]
    assert not m.move_app_to_usb(name)[0]
    assert not m.remove_app(name)[0]
    assert not m.queue_usb_apk(name,source,None)[0]
    inbox=usb/'updates'
    inbox.mkdir()
    with patch.object(m.apkinfo,'info',return_value={'package':'test.app','icon_png':b'x'}), \
         patch.object(m,'build_ipk',side_effect=AssertionError('must never repackage')), \
         patch.object(m,'lunapub_until',side_effect=AssertionError('must never install')):
        assert m.rebuild_app(name)[0] and (inbox/name).read_bytes()==b'old'
        assert m.install_apk(source,'upload')[0] and (inbox/name).read_bytes()==b'new'
        with patch.object(m.bundleapk,'is_compact',return_value=True):
            ok,msg=m.install_apk(source,'upload')
            assert not ok and 'internal storage' in msg and (inbox/name).read_bytes()==b'new'
        assert not m.install_apk(source,'upload',b'split')[0]
        with patch.object(m.shutil,'copyfileobj',side_effect=OSError('full')):
            assert not m.install_apk(source,'upload')[0]
        assert (inbox/name).read_bytes()==b'new' and len(list(inbox.iterdir()))==1
        assert live.read_bytes()==b'old'
        live.unlink()
        assert not m.install_apk(source,'upload')[0]
    (pkg/'app.apk').unlink()
    (pkg/'app.apk').symlink_to('/tmp/usb/sda/sda1/webosatl/app.apk')
    assert not m.helper_moved(name)
    (pkg/'app.apk').unlink()
    (pkg/'app.apk').write_bytes(b'internal')
    assert not m.helper_moved(name)
    # The internal path still refreshes a stale cache.
    with patch.object(m,'prepare_app',return_value='compiled') as prepare:
        refresh()
        prepare.assert_called_once_with(name)
        assert not cache.exists()
print('PASS: protected wrapper, reinstall, replacement, split, failed writes, offline and ordinary paths')
