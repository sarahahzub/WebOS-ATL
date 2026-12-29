"""webOS 3's web pages app: only there, its package, launchers made before it, and the helper's own rules."""
import hashlib
import io
import json
import os
import re
import sys
import tarfile
import tempfile
import threading
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'manager'))
import atlweb
import nrmgr as m


def members(ipk):
    out, i = {}, 8
    while i < len(ipk):
        n = int(ipk[i + 48:i + 58])
        out[ipk[i:i + 16].decode().strip()] = ipk[i + 60:i + 60 + n]
        i += 60 + n + n % 2
    return out


# the package
data = tarfile.open(fileobj=io.BytesIO(members(atlweb.web_ipk(b'icon'))['data.tar.gz']))
names = data.getnames()
base = './usr/palm/applications/' + atlweb.WEB_ID
assert names.index(base) < min(i for i, n in enumerate(names) if n.startswith(base + '/')), 'webOS 3 wants the folder first'
get = lambda n: data.extractfile(base + '/' + n).read().decode()
conf, info = json.loads(get('helper.json')), json.loads(get('appinfo.json'))
assert info['id'] == atlweb.WEB_ID and info['version'] == atlweb.VERSION and info['visible'] is False
script = get('webOSUserScripts/userScript.js')
assert script == get('page.js') and '@' not in re.sub(r'/\*.*?\*/', '', script, flags=re.S)
assert 'ws://127.0.0.1:%d/%s/ws' % (conf['port'], conf['token']) in script
assert atlweb.web_ipk(b'icon') != atlweb.web_ipk(b'icon'), 'every TV has its own key'
assert info['handlesRelaunch'] is False, 'or webOS shows it only once'
assert info['vendorExtension'] == {'allowCrossDomain': False}, 'or each page may read all other sites'
shipped = json.dumps(info, sort_keys=True) + get('index.html') + atlweb._web('page.js')
assert (atlweb.VERSION, hashlib.sha256(shipped.encode()).hexdigest()[:16]) == ('1.0.1', '5b4f854d52a6a470'), \
    'the web app changed: raise atlweb.VERSION (once 1.0.1 is released), then this pin'

# only on webOS 3, once, and not in the list of Android apps
for release, there, want in (('3.4.3', None, 1), ('3.9.3', '0.9.0', 1), ('3.9.3', atlweb.VERSION, 0), ('4.4.2', None, 0),
                             ('10.3.2', None, 0), ('30.1', None, 0), (None, None, 0)):
    with tempfile.TemporaryDirectory() as d:
        app = Path(d, atlweb.WEB_ID)
        os.makedirs(Path(d, 'mgr', 'work'))
        Path(d, 'mgr', 'icon.png').write_bytes(b'icon')
        if there:
            app.mkdir()
            app.joinpath('appinfo.json').write_text(json.dumps({'version': there}))
            app.joinpath('helper.json').write_text('{}')
        with patch.object(m, 'APPS', d), patch.object(m, 'D', d + '/mgr'), patch.object(m, 'WORK', d + '/mgr/work'), \
                patch.object(m.jail_config, 'webos_release', return_value=release), patch.object(m, 'log'), \
                patch.object(m, 'lunapub_until', return_value='{"state": "installed"}') as call:
            m.web_app_sync()
            assert call.call_count == want, (release, there)
            assert m.installed() == [] and os.listdir(m.WORK) == []

# an app made before: its launcher gets the new way on webOS 3 only
new = m.RUN_SH.replace('@MANAGER@', m.MANAGER_ID).encode()
old = new.replace(m.WEB_RUN + b'el', b'')
assert m.WEB_RUN not in old and b'\n' + m.WEB_LIB in old
for release, want in (('3.9.3', new), ('10.3.2', old)):
    with patch.object(m, '_launcher', return_value=('/x/run.sh', old)), patch.object(m, '_publish') as out, \
            patch.object(m.jail_config, 'webos_release', return_value=release):
        assert m.upgrade_launcher_stamp('x') is (want is new)
        assert not out.called or out.call_args[0][1] == want

# addresses
h = atlweb.Helper.__new__(atlweb.Helper)
h.base, h.data, h.url = 'http://127.0.0.1:20000/key/', '/d', 'about:blank'
assert h.app_url(h.base + 'f/pages/a%20b.html?atl=3#x') == 'file:///d/pages/a b.html#x'
assert h.app_url(h.base + 'f/assets-1/i.html?q=1&atl=3#/r') == 'file:///d/assets-1/i.html?q=1#/r'
assert h.app_url(h.base + 'd/3') == 'about:blank' and h.app_url('https://a.b/c') == 'https://a.b/c'
assert atlweb.with_script(b'<!-- a --><!DOCTYPE html><p>', b'x("</script>")') == \
    b'<!-- a --><!DOCTYPE html><script>x("<\\/script>")</script><p>'

# where BACK can go: (the page says how it came and how long the history is; what we asked for) -> index, first page
def history(*pages):
    h.index, h.first, h.entries, h.how, h.here = 0, 1, 1, '', ''
    for want, how, n, href in pages:
        h.how = want
        h.came({'how': how, 'n': n, 'href': href})
        h.here = href
    return h.index, h.first


assert history(('new', 0, 2, 'a')) == (1, 1), 'the first page'
assert history(('new', 0, 2, 'a'), ('', 0, 3, 'b')) == (2, 1), 'a link'
assert history(('new', 0, 2, 'a'), ('', 0, 3, 'b'), ('back', 2, 3, 'a')) == (1, 1), 'and back'
assert history(('new', 0, 2, 'a'), ('new', 0, 2, 'b')) == (1, 1), 'a load in the place of one that still loads'
assert history(('new', 0, 1, 'a')) == (0, 0), 'also of the start page'
assert history(('new', 0, 2, 'a'), ('', 1, 2, 'a')) == (1, 1), 'reload'
assert history(('new', 0, 2, 'a'), ('', 2, 3, 'a')) == (1, 1), 'back from a page that is not connected'
assert history(('new', 0, 2, 'a'), ('', 0, 4, 'c')) == (3, 1), 'on from one'

# the page's window and the app's: what xdgshim and webOS are told
with tempfile.TemporaryDirectory() as d, patch.object(atlweb.Helper, 'launcher'), patch.object(atlweb.Helper, 'log'):
    h = atlweb.Helper(d, 'app', 20000, 'key')
    h.page = type('P', (), {'send': lambda self, **o: None})()
    told = lambda: (Path(d, 'front').read_text().strip() if Path(d, 'front').exists() else '', [x['id'] for x in h.launches])
    front = [atlweb.WEB_ID]
    h.nav = 1
    h.step('blank', 1)
    h.do_bg('ffffffff')
    h.do_show('')
    assert told() == ('', []), 'nothing to show yet'
    h.step('open', 1)
    assert told() == ('hold', front)
    h.on_visible(False)
    h.do_hide('')
    assert told() == ('raise', front), 'the app itself is never launched'
    h.on_visible(True)
    assert told() == ('', front)
    h.on_visible(False)
    assert told() == ('raise', front), 'a page that comes too late goes back'
    h.on_visible(True)
    h.do_show('')
    h.on_visible(False)
    assert told() == ('hold', front * 2)
    h.on_visible(True)
    assert told() == ('', front * 2) and h.front == '', 'Home'
    h.do_hide('')
    h.do_bg('0')
    h.do_show('')
    assert told() == ('', front * 2), 'a transparent page is a layer'
    h.do_bg('ff000000')
    assert told() == ('hold', front * 3)

    # a page that was on screen and left it is stopped: the next one needs a new start of the web app, itself it does not
    sent, h.launches = [], []
    h.page = type('P', (), {'send': lambda self, **o: sent.append(o['cmd'])})()
    h.on_visible(False)
    h.do_hide('')
    h.on_visible(True)
    h.on_visible(False)
    h.step('done', 0)
    assert h.stopped() and not sent
    h.do_js('1')
    assert h.queue == ['1'] and not sent, 'kept until the page goes on'
    h.do_show('')
    h.on_visible(False)
    assert sent == ['js'] and not h.queue and [x['id'] for x in h.launches] == front
    h.do_hide('')
    h.on_visible(True)
    h.launches = []
    h.do_load('http://a.b/c')
    assert sent == ['js'] and h.page is None and h.stage == 'starting' and not h.stopped()
    assert h.launches == [None, {'id': atlweb.WEB_ID, 'preload': 'full', 'keepAlive': True}]

    # a page waits for the app's answer; what nobody waits for is not kept
    sent = []
    with patch.object(h, 'emit', sent.append):
        t = threading.Thread(target=lambda: sent.append(h.call('__jsi', '{}')))
        t.start()
        while not h.answers:
            pass
        n = next(iter(h.answers))
        with h.answered:
            h.answers[n] = '42'
            h.answered.notify_all()
        t.join()
        assert sent == ['call %s __jsi {}' % n, '42'] and not h.answers
        h.step('', 0)
        h.do_js("x;atlBridge.call('__jsr',{i:7,v:r});})()")
        assert sent[-1].endswith('__jsr {"i":7,"v":null}') and not h.queue, 'no page: the app gets its answer'
print('Web page checks passed')
