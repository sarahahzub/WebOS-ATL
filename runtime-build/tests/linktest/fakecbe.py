#!/usr/bin/env python3
"""fakecbe.py: a stand-in for the TV web engine helper (atlcbe) on the harness, to test ATL's side of the control
protocol. It answers "load" with started/finished, then reports the app-scheme link the page would open the way the
engine does: FAKE_MODE=aborted ("aborted <url>"), failed ("failed -302 <url>") or both (failed, then aborted).
A page /cookies has cookies, which reach the engine's file at "cookies flush", as in the real one; FAKE_COOKIES=<file>
is such a file of a real Chromium to use instead. A page /churn gets new cookies all the time. As in LG's engine, a
commit that meets a reader's lock fails, and the engine then keeps its own lock for good."""
import os, random, re, shutil, socket, sqlite3, sys, threading, time
data = next(a.split('=', 1)[1] for a in sys.argv if a.startswith('--data='))
mode = os.environ.get('FAKE_MODE', 'aborted')
srv = socket.socket(); srv.bind(('127.0.0.1', 0)); srv.listen(1)
open(os.path.join(data, 'control.port'), 'w').write(str(srv.getsockname()[1]))
c, _ = srv.accept(); f = c.makefile('rwb', buffering=0)
lock = threading.Lock()
def emit(s):
    with lock: f.write((s + '\n').encode())
def link(url):
    time.sleep(1.2)
    if mode in ('failed', 'both'): emit('failed -302 ' + url)
    if mode in ('aborted', 'both'): emit('aborted ' + url)
# the cookies linkredir.py's /cookies sets: host, name, value, encrypted, path, https only, seconds to live, partition.
# sid is in the form Chrome has written since 130 (the domain's SHA-256 first), old in the one before, lg as LG's engine of
# webOS 10 writes it: without the "v10". FAKE_SECURE=secure names the column as webOS 4 does
SID = bytes.fromhex('7631302bb01eebe40ccff8b9d3b700273158b01eee6bedeecab4de6dba0816a56b0038926600ef872108391f027332dc83d62b')
OLD = bytes.fromhex('7631301a2e2aad7c0d6d5d1652387d1b70faa4')
COOKIES = [('127.0.0.1', 'sid', '', SID, '/', 0, 9999, ''), ('127.0.0.1', 'old', '', OLD, '/', 0, 9999, ''),
           ('127.0.0.1', 'lg', '', OLD[3:], '/', 0, 9999, ''),
           ('127.0.0.1', 'deep', 'no', b'', '/other', 0, 9999, ''), ('127.0.0.1', 'late', 'no', b'', '/', 0, -9, ''),
           ('127.0.0.1', 'tls', 'no', b'', '/', 1, 9999, ''), ('127.0.0.1', 'framed', 'no', b'', '/', 0, 9999, 'https://a.b'),
           ('.0.0.1', 'parent', 'yes', b'', '/', 0, 9999, ''), ('.example.com', 'foreign', 'no', b'', '/', 0, 9999, ''),
           ('27.0.0.1', 'tail', 'no', b'', '/', 0, 9999, '')]
state = {'cookies': [], 'stored': [], 'stuck': None}
writing = threading.Lock()
def store():
    with writing: write()
def write():
    if state['stuck']: return
    if state['stored'] is state['cookies']: return  # nothing new: the engine does not write
    state['stored'] = state['cookies']
    d = os.path.join(data, 'user-data'); os.makedirs(d, exist_ok=True); p = os.path.join(d, 'Cookies')
    if os.environ.get('FAKE_COOKIES') and state['cookies']:
        shutil.copyfile(os.environ['FAKE_COOKIES'], p); return
    db = sqlite3.connect(p, timeout=0, check_same_thread=False); db.execute('PRAGMA journal_mode=TRUNCATE')
    db.execute('CREATE TABLE IF NOT EXISTS cookies(creation_utc INTEGER, host_key TEXT, top_frame_site_key TEXT, name TEXT,'
               ' value TEXT, encrypted_value BLOB, path TEXT, expires_utc INTEGER, ' + os.environ.get('FAKE_SECURE', 'is_secure') + ' INTEGER)')
    db.execute('DELETE FROM cookies')
    now = int((time.time() + 11644473600) * 1e6)
    for n, (h, k, v, e, pa, s, ttl, site) in enumerate(state['cookies']):
        db.execute('INSERT INTO cookies VALUES(?,?,?,?,?,?,?,?,?)', (n, h, site, k, v, e, pa, now + ttl * 1000000, s))
    try:
        db.commit(); db.close()
    except sqlite3.OperationalError as e:
        state['stuck'] = db; print('fakecbe: STUCK', e, flush=True)
def churn():
    n = 0
    while state['cookies'] or not n:
        n += 1
        state['cookies'] = [('127.0.0.1', k, str(n), b'', '/', 0, 9999, '') for k in 'ab'] + \
                           [('.example.com', 'fill%d' % i, 'x' * 1500, b'', '/', 0, 9999, '') for i in range(100)]
        store(); time.sleep(random.uniform(0.001, 0.03))
for line in f:
    line = line.decode(errors='replace').rstrip('\n')
    cmd, _, arg = line.partition(' ')
    print('fakecbe: cmd', cmd, arg[:120], flush=True)
    if cmd == 'cookies':
        if arg == 'clear':
            with writing: state['cookies'] = []
        threading.Timer(0.05, store).start()  # the engine writes on another thread, a little later
    if cmd != 'load':
        continue
    if arg.endswith('/cookies'): state['cookies'] = COOKIES
    if arg.endswith('/churn'): threading.Thread(target=churn, daemon=True).start()
    emit('started'); emit('finished ' + arg); emit('progress 1.00')
    if arg.startswith('file://'):
        m = re.search(r"location\.href='([^']+)'", open(arg[7:], errors='replace').read())
        if m: threading.Thread(target=link, args=(m.group(1),)).start()
    elif '/redir' in arg:
        threading.Thread(target=link, args=('atltest://redirect?code=2&state=s2',)).start()
