#!/usr/bin/env python3
"""fakecbe.py: a stand-in for the TV web engine helper (atlcbe) on the harness, to test ATL's side of the control
protocol. It answers "load" with started/finished, then reports the app-scheme link the page would open the way the
engine does: FAKE_MODE=aborted ("aborted <url>"), failed ("failed -302 <url>") or both (failed, then aborted)."""
import os, re, socket, sys, threading, time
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
for line in f:
    line = line.decode(errors='replace').rstrip('\n')
    cmd, _, arg = line.partition(' ')
    print('fakecbe: cmd', cmd, arg[:120], flush=True)
    if cmd != 'load':
        continue
    emit('started'); emit('finished ' + arg); emit('progress 1.00')
    if arg.startswith('file://'):
        m = re.search(r"location\.href='([^']+)'", open(arg[7:], errors='replace').read())
        if m: threading.Thread(target=link, args=(m.group(1),)).start()
    elif '/redir' in arg:
        threading.Thread(target=link, args=('atltest://redirect?code=2&state=s2',)).start()
