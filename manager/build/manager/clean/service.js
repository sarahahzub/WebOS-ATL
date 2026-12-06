// io.github.sarahahzub.webosatl.clean.service: removes the ATL WebOS manager's Android apps after the manager is
// uninstalled, then itself. webOS has no uninstall hook for developer apps; this uses two public LG APIs instead
// (tested on an LG webOS 10.3.2 TV):
//  - the manager's service keeps a marker in a DB8 kind marked private, which webOS deletes with the manager;
//  - "arm" registers a persistent Activity Manager activity whose trigger is a DB8 watch on that kind. Deleting the
//    kind fires the watch, and the Activity Manager starts this service and calls "fired" (nothing runs meanwhile).
// "fired" removes nothing unless the kind is really gone (find answers "kind not registered"): a manager update keeps
// the kind, and any other firing (DB8 restart, an error) only re-arms. The app list comes from the manager ("arm",
// at every install and removal) and is kept in this service's own private kind. The jailed service cannot call
// appInstallService directly ("Denied method call"); it runs luna-send-pub like the manager does.
var Service = require('webos-service');
var cp = require('child_process');
var ID = 'io.github.sarahahzub.webosatl.clean.service';
var SELF_APP = 'io.github.sarahahzub.webosatl.clean';
var MANAGER = 'io.github.sarahahzub.webosatl';
var MKIND = MANAGER + '.service.alive:1';
var AKIND = ID + '.apps:1';
var PREFIX = 'io.github.sarahahzub.webosatl.app.';
var S = new Service(ID);

function log(s) { console.log('clean: ' + s); }

function arm(cb) {
	S.call('luna://com.palm.activitymanager/create', {
		start: true, replace: true,
		activity: {
			name: 'webosatl-uninstall-cleanup', description: 'ATL WebOS: remove the Android apps when the manager is uninstalled',
			type: { foreground: true, persist: true },
			trigger: { method: 'luna://com.palm.db/watch', key: 'fired', params: { query: { from: MKIND, where: [{ prop: 'alive', op: '=', val: false }] } } },
			callback: { method: 'luna://' + ID + '/fired', params: {} }
		}
	}, function (r) { log('create activity ' + JSON.stringify(r.payload)); cb(r.payload); });
}

function saveApps(apps, cb) {
	S.call('luna://com.palm.db/putKind', { id: AKIND, owner: ID, private: true, indexes: [{ name: 'k', props: [{ name: 'k' }] }] }, function (a) {
		S.call('luna://com.palm.db/del', { query: { from: AKIND } }, function () {
			S.call('luna://com.palm.db/put', { objects: [{ _kind: AKIND, k: 'apps', apps: apps }] }, function (p) { cb(a.payload, p.payload); });
		});
	});
}

function loadApps(cb) {
	S.call('luna://com.palm.db/find', { query: { from: AKIND } }, function (r) {
		var res = r.payload && r.payload.results;
		cb(res && res.length && Array.isArray(res[0].apps) ? res[0].apps : []);
	});
}

function devRemove(id, cb) {
	cp.execFile('/usr/bin/luna-send-pub', ['-n', '1', '-w', '30000', 'luna://com.webos.appInstallService/dev/remove', JSON.stringify({ id: id })],
		function (e, so, se) { log('dev/remove ' + id + ': ' + (e ? e.message : 'ok') + ' ' + (so || '') + (se || '')); cb(); });
}

S.register('arm', function (m) {
	var apps = (m.payload && Array.isArray(m.payload.apps) ? m.payload.apps : []).filter(function (a) { return typeof a === 'string' && a.indexOf(PREFIX) === 0; });
	// only watch a marker that is there: a watch on a missing kind fails at once, which fires the trigger, and
	// "fired" would then read the missing kind as an uninstalled manager
	S.call('luna://com.palm.db/find', { query: { from: MKIND } }, function (r) {
		var p = r.payload || {};
		if (!p.returnValue || !p.results || !p.results.length) {
			m.respond({ returnValue: false, errorText: 'the manager marker is not there (' + (p.errorCode || 'empty') + '): not armed' });
			return;
		}
		saveApps(apps, function (kind, put) {
			arm(function (act) { m.respond({ returnValue: !!(act && act.returnValue && put && put.returnValue), apps: apps.length, kind: kind, put: put, activity: act }); });
		});
	});
});

function cleanup() {
	loadApps(function (apps) {
		log('the manager was uninstalled: removing ' + apps.length + ' apps');
		var i = 0;
		var next = function () {
			if (i < apps.length) { devRemove(apps[i++], next); return; }
			setTimeout(function () { devRemove(SELF_APP, function () {}); }, 2000);
		};
		next();
	});
}

S.register('fired', function (m) {
	var act = (m.payload && m.payload.$activity) || {};
	log('fired ' + JSON.stringify(act.trigger || {}));
	if (act.activityId)
		S.call('luna://com.palm.activitymanager/complete', { activityId: act.activityId }, function () {});
	S.call('luna://com.palm.db/find', { query: { from: MKIND } }, function (r) {
		var p = r.payload || {};
		if (p.returnValue || p.errorCode !== -3970) {
			log('the manager is still installed (' + (p.returnValue ? 'marker found' : 'error ' + p.errorCode) + '): re-arm');
			arm(function () {});
			return;
		}
		// the app list exists only after an "arm" that saw the marker: without it this was never armed for real
		S.call('luna://com.palm.db/find', { query: { from: AKIND } }, function (q) {
			var qp = q.payload || {};
			if (!qp.returnValue || !qp.results || !qp.results.length) {
				log('marker gone but never armed with it: nothing removed');
				return;
			}
			cleanup();
		});
	});
	m.respond({ returnValue: true });
});
