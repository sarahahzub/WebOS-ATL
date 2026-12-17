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

# A whole "fired" pass. webos-service ends the process 5 s after its last activity, and answering the request ends
# the request's own, so the pass must hold one until it is over; webOS lists the apps for luna-send-pub only with
# dev/listApps (listApps and getAppInfo are denied).
PASS = r"""
var fs = require('fs'), Module = require('module');
var P = 'io.github.sarahahzub.webosatl.app.';
var installed = [P + 'one', P + 'two', P + 'three', 'com.other.app', 'io.github.sarahahzub.webosatl.clean'];
var removed = [], denied = 0, handlers = {}, active = 0, idleDuringPass = false, selfRemoved = false, retries = [];
var am = {
  create: function (name, cb) { active++; cb({ isInternalActivity: true, activityId: 'internal_' + name }); },
  complete: function (a) { if (a.completed) return; a.completed = true; active--; }
};
function FakeService() { this.activityManager = am; }
FakeService.prototype.register = function (name, h) { handlers[name] = h; return { on: function () {} }; };
FakeService.prototype.call = function (uri, p, cb) {
  var r = { returnValue: true };
  if (/db\/find$/.test(uri))
    r = p.query.from.indexOf('.service.alive') > 0 ? { returnValue: false, errorCode: -3970 }
      : { returnValue: true, results: [{ _id: 'atlcleanstate1', apps: [P + 'one', P + 'two'], usb: false, since: 0 }] };
  if (/activitymanager\/create$/.test(uri)) retries.push('arm');
  if (/activitymanager\/cancel$/.test(uri)) retries.push('cancel');
  setImmediate(function () { cb({ payload: r }); });
};
var cp = {
  execFile: function (bin, args, opt, cb) {
    var uri = args[args.length - 2], p = JSON.parse(args[args.length - 1]), out = '{"returnValue":true}';
    if (/\/listApps$|getAppInfo$/.test(uri) && !/dev\/listApps$/.test(uri)) { denied++; out = '{"returnValue":false,"errorCode":-1,"errorText":"Denied method call"}'; }
    if (/dev\/listApps$/.test(uri))
      out = JSON.stringify({ subscribed: false, returnValue: true, apps: installed.map(function (id) { return { id: id, title: id }; }) });
    if (/dev\/remove$/.test(uri)) {
      if (p.id === 'io.github.sarahahzub.webosatl.clean') selfRemoved = true;
      else { removed.push(p.id); installed = installed.filter(function (x) { return x !== p.id; }); }
    }
    setTimeout(function () { cb(null, out + '\n', ''); }, 5);
  }
};
// the idle check: nothing may let the process end before the helper removes itself
setInterval(function () { if (active === 0 && !selfRemoved) idleDuringPass = true; }, 1);
var src = fs.readFileSync(process.argv[1], 'utf8');
var m = new Module(process.argv[1]);
var realLoad = Module._load;
Module._load = function (req) { return req === 'webos-service' ? FakeService : req === 'child_process' ? cp : realLoad.apply(this, arguments); };
m._compile(src, process.argv[1]);
handlers.fired({ payload: { $activity: { activityId: 7, trigger: { fired: true } } }, respond: function () {} });
var t0 = Date.now();
var wait = setInterval(function () {
  if ((selfRemoved && active === 0) || Date.now() - t0 > 20000) {
    console.log(JSON.stringify({ removed: removed, left: installed, selfRemoved: selfRemoved, active: active,
      idleDuringPass: idleDuringPass, denied: denied, retries: retries }));
    process.exit(0);
  }
}, 20);
"""

r = subprocess.run(['node', '-e', PASS, str(SERVICE)], capture_output=True, text=True, timeout=60)
assert r.returncode == 0, r.stderr
res = json.loads(r.stdout.strip().splitlines()[-1])
assert sorted(res['removed']) == sorted(['io.github.sarahahzub.webosatl.app.' + n for n in ('one', 'two', 'three')]), res
assert res['left'] == ['com.other.app', 'io.github.sarahahzub.webosatl.clean'], res   # others' apps stay
assert res['selfRemoved'] and res['active'] == 0, res        # held to the end, released after
assert not res['idleDuringPass'], res                        # the process could not end mid-pass
assert res['denied'] == 0, res                               # no call luna-send-pub is denied
assert res['retries'] == ['arm', 'cancel'], res              # retry armed before the first removal, cancelled at the end
print('Cleanup state checks passed')

# A stale callback during an update, a DB error, or an unarmed helper must not
# remove apps. Keep the event loop free to exit after each callback completes.
GUARDS = r"""
var Module = require('module'), handlers = {}, current, active = 0, pending = 0;
var assert = require('assert');
function FakeService() {
  this.activityManager = {
    create: function (name, cb) {
      active++;
      setTimeout(function () { cb({name:name}); }, 20);
    },
    complete: function () { active--; }
  };
}
FakeService.prototype.register = function (name, cb) { handlers[name] = cb; };
FakeService.prototype.call = function (uri, p, cb) {
  var result = {returnValue:true};
  if (/db\/find$/.test(uri)) {
    if (/alive:1$/.test(p.query.from)) result = current;
    else result = {returnValue:true, results:[]};
  }
  pending++;
  setImmediate(function () { pending--; cb({payload:result}); });
};
var load = Module._load;
Module._load = function (name) {
  if (name === 'webos-service') return FakeService;
  if (name === 'child_process') return {execFile:function () { throw Error('Unexpected app operation'); }};
  return load.apply(this, arguments);
};
require(process.argv[1]);
var cases = [
  ['fired',{returnValue:true,results:[{alive:true}]}],
  ['fired',{returnValue:false,errorCode:-3963}],
  ['fired',{returnValue:false,errorCode:-3970}],
  ['retry',{returnValue:true,results:[{alive:true}]}],
  ['retry',{returnValue:false,errorCode:-3963}]
];
var completed = 0;
function test() {
  var c = cases.shift(), replies = 0;
  if (!c) { console.log('guards passed '+completed); return; }
  current = c[1];
  handlers[c[0]]({payload:{$activity:{activityId:41}},respond:function () { replies++; }});
  function check() {
    if (pending || active) { setTimeout(check, 5); return; }
    assert.strictEqual(replies, 1);
    completed++;
    test();
  }
  setTimeout(check, 5);
}
test();
"""
r = subprocess.run(['node', '-e', GUARDS, str(SERVICE)], capture_output=True, text=True, timeout=10)
assert r.returncode == 0 and 'guards passed 5' in r.stdout, (r.stdout, r.stderr)
print('Cleanup guard checks passed')
