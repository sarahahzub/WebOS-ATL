"""The cleanup helper's saved app list against db8's rules: a caller's _id has at most 16 characters, and replacing
an existing object needs its current _rev. Runs the helper's service.js in Node with a fake db8. No TV needed."""
import json
import shutil
import subprocess
import sys
from pathlib import Path

SERVICE = Path(__file__).resolve().parents[1] / 'manager' / 'clean' / 'service.js'
if not shutil.which('node'):
    print('Cleanup state checks skipped (no node)')
    sys.exit(0)

HARNESS = r"""
var fs = require('fs'), vm = require('vm'), Module = require('module');
var db = {}, rev = 100, calls = [];
function FakeService() {}
FakeService.prototype.register = function () { return { on: function () {} }; };
FakeService.prototype.call = function (uri, p, cb) {
  calls.push(uri);
  var r;
  if (/putKind$/.test(uri)) r = { returnValue: true };
  else if (/\/get$/.test(uri)) r = { returnValue: true, results: p.ids.map(function (i) { return db[i]; }).filter(Boolean) };
  else if (/\/put$/.test(uri)) {
    var o = p.objects[0];
    if (o._id.length > 16) r = { returnValue: false, errorCode: -3968, errorText: 'db: Invalid _id length' };
    else if (db[o._id] && o._rev !== db[o._id]._rev) r = { returnValue: false, errorCode: -3960, errorText: 'db: _rev must be specified for existing objects' };
    else { o = JSON.parse(JSON.stringify(o)); o._rev = ++rev; db[o._id] = o; r = { returnValue: true, results: [{ id: o._id, rev: o._rev }] }; }
  } else if (/\/find$/.test(uri)) r = { returnValue: true, results: Object.keys(db).map(function (k) { return db[k]; }) };
  else r = { returnValue: true };
  setImmediate(function () { cb({ payload: r }); });
};
var src = fs.readFileSync(process.argv[1], 'utf8') + '\nmodule.exports = { saveState: saveState, loadState: loadState };';
var m = new Module(process.argv[1]);
var realLoad = Module._load;
Module._load = function (req) { return req === 'webos-service' ? FakeService : realLoad.apply(this, arguments); };
m._compile(src, process.argv[1]);
var out = [];
m.exports.saveState({ apps: ['a', 'b'], usb: false, since: 0 }, function (k, p1) {
  out.push(p1.returnValue);
  m.exports.saveState({ apps: ['b'], usb: true, since: 5 }, function (k2, p2) {
    out.push(p2.returnValue);
    m.exports.loadState(function (st) {
      console.log(JSON.stringify({ saves: out, state: st, objects: Object.keys(db).length }));
      process.exit(0);
    });
  });
});
"""

r = subprocess.run(['node', '-e', HARNESS, str(SERVICE)], capture_output=True, text=True, timeout=30)
assert r.returncode == 0, r.stderr
res = json.loads(r.stdout.strip().splitlines()[-1])
assert res['saves'] == [True, True], res        # the first save creates it, the second replaces it with its _rev
assert res['objects'] == 1, res
assert res['state'] == {'apps': ['b'], 'usb': True, 'since': 5}, res
print('Cleanup state checks passed')
