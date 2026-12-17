"""A cold JS service must stay alive while an LS2 callback is its only work."""
import shutil
import subprocess
import sys
from pathlib import Path

if not shutil.which('node'):
    sys.exit('Node is required for the cleanup lifetime test')
manager = Path(__file__).resolve().parents[1] / 'manager'

# Native LS2 handles can be unreferenced. Emulate that with unref() and no
# polling, extra timer or forced process exit. Both early exit and leaked
# timers should fail this test.
fixture = r"""
var Module = require('module'), load = Module._load, handlers = {};
var action = process.argv[2], marker = process.argv[3] === 'service';
var calls = [], removals = [];
function Service() {}
Service.prototype.register = function (n, h) { handlers[n] = h; };
Service.prototype.call = function (uri, args, cb) {
  var p = {returnValue:true, results:[]};
  calls.push(uri.split('/').pop());
  if (args.query && /alive:1$/.test(args.query.from)) {
    if (action !== 'arm') p = {returnValue:false, errorCode:-3970};
    else if (!marker) p.results = [{alive:true}];
  } else if (args.query) {
    p.results = [{_id:'atlcleanstate1', apps:[], usb:false, since:0}];
  }
  setTimeout(function () { cb({payload:p}); }, 5).unref();
};
Service.prototype.activityManager = {create:function (name, cb) {cb({});}, complete:function () {}};
var cp = {execFile:function (bin, args, options, cb) {
  var id = 'io.github.sarahahzub.webosatl.clean';
  if (/dev\/remove$/.test(args[args.length-2])) removals.push(JSON.parse(args[args.length-1]).id);
  setImmediate(function () { cb(null, JSON.stringify({returnValue:true,apps:[{id:id}]}),''); });
}};
Module._load = function (name) {
  if (name === 'webos-service') return Service;
  if (name === 'child_process') return cp;
  return load.apply(this,arguments);
};
require(process.argv[1]);
var ok = false;
handlers[action]({payload:{},respond:function (r) {ok=r.returnValue;}});
process.on('exit',function () {
  if (!ok || (action === 'arm' ? calls.indexOf(marker?'put':'create') < 0 :
      removals.join(',') !== 'io.github.sarahahzub.webosatl.clean')) {
    console.error('premature exit',action,calls,removals);
    process.exitCode=1;
  }
});
"""
for folder, action in [('service', 'arm'), ('clean', 'arm'), ('clean', 'fired'), ('clean', 'retry')]:
    subprocess.run(['node', '-e', fixture, str(manager / folder / 'service.js'), action, folder],
                   check=True, timeout=8, stdout=subprocess.DEVNULL)
print('Cleanup lifetime checks passed')
