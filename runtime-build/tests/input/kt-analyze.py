#!/usr/bin/env python3
"""kt-analyze.py OUTDIR: summarize a keytest run (app.log + steps.txt from keyrun-kt.sh): per step, what the app saw,
then the checks the input plan asks for (DOWN/UP pairs, one downTime per press, event time on the uptime clock,
repeat timing, long press, path, touch mode)."""
import re, sys, statistics as st
d = sys.argv[1]
lines = open(d + '/app.log', errors='replace').read().split('\n')
steps = [(int(l.split(' ', 1)[0]), l.split(' ', 1)[1]) for l in open(d + '/steps.txt').read().strip().split('\n')]
kv = lambda s: dict(re.findall(r'(\w+)=(\S+)', s))
def short(l):
    l = l[3:]
    if l.startswith('key ') or l.startswith('vkey '):
        f = kv(l); w = l.split()[0] + (' ' + l.split()[1] if l.startswith('vkey') else '')
        return '%s %s %s rep=%s flags=%s lag=%s' % (w, 'DOWN' if f['a'] == '0' else 'UP', f['name'].replace('KEYCODE_', ''), f['rep'], f['flags'], f['lag'])
    return l[:120]
allkeys = []
for i, (start, name) in enumerate(steps):
    end = steps[i + 1][0] if i + 1 < len(steps) else len(lines)
    ev = [l for l in lines[start:end] if l.startswith('KT ')]
    print('== %s (%d events)' % (name, len(ev)))
    out = []; prev = None; n = 0
    for l in ev:
        s = short(l)
        if s == prev: n += 1; continue
        if prev: out.append(prev + ('  x%d' % (n + 1) if n else ''))
        prev = s; n = 0
    if prev: out.append(prev + ('  x%d' % (n + 1) if n else ''))
    for o in out[:24]: print('   ', o)
    if len(out) > 24: print('    ... %d more' % (len(out) - 24))
    for l in ev:
        if l.startswith('KT key '):
            f = kv(l); f['step'] = name; allkeys.append(f)
print('\n== checks (activity-level key events)')
print('key events:', len(allkeys), ' codes outside 0..maxKeyCode:', sum(1 for f in allkeys if not 0 < int(f['code']) <= 288))
lags = [int(f['lag']) for f in allkeys]
print('lag = uptimeMillis - eventTime: min %d median %d max %d ms' % (min(lags), st.median(lags), max(lags)))
held = {}; unpaired = []
for f in allkeys:
    c = f['code']
    if f['a'] == '0':
        if c in held and f['rep'] == '0': unpaired.append(('DOWN again without UP', f['name'], f['step']))
        if f['rep'] == '0' or c not in held: held[c] = f
        elif held[c]['down'] != f['down']: unpaired.append(('repeat with a new downTime', f['name'], f['step']))
    else:
        if c not in held: unpaired.append(('UP without DOWN', f['name'], f['step']))
        elif held[c]['down'] != f['down']: unpaired.append(('UP with another downTime', f['name'], f['step']))
        held.pop(c, None)
for u in unpaired: print('  PAIRING:', *u)
for c, f in held.items(): print('  PAIRING: DOWN never released', f['name'], f['step'])
for name in [s for _, s in steps if s.startswith('hold')]:
    ks = [f for f in allkeys if f['step'] == name and f['a'] == '0']
    if not ks: continue
    t = [int(f['evt']) for f in ks]
    gaps = [b - a for a, b in zip(t, t[1:])]
    lp = sum(1 for f in ks if int(f['flags'], 16) & 0x80)
    print('%s: %d downs, first repeat after %s ms, then every %s ms (median), FLAG_LONG_PRESS on %d' % (
        name, len(ks), gaps[0] if gaps else '-', st.median(gaps[1:]) if len(gaps) > 1 else '-', lp))
seen_view = sum(1 for l in lines if l.startswith('KT vkey'))
print('key events seen by the focused view (vkey):', seen_view, ' by the Activity:', len(allkeys))
print('sources:', sorted(set(f['src'] for f in allkeys)), ' devices:', sorted(set(f['dev'] for f in allkeys)),
      ' touch mode true on', sum(1 for f in allkeys if f['touch'] == 'true'), 'events')
print('getCurrentFocus null on', sum(1 for f in allkeys if f['focus'] == 'null'), 'of', len(allkeys))
for tag in ('click', 'longclick', 'onBackPressed', 'onKeyLongPress', 'hover', 'touch', 'gmotion', 'device', 'READY'):
    print('%-15s %d' % (tag, sum(1 for l in lines if l.startswith('KT ' + tag))))
