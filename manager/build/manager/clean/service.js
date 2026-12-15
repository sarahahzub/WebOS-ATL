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
//
// The cleanup removes each app (closed first, removal checked, three tries) and the apps' folders the manager made
// on a USB drive (<drive>/webosatl/<app id>, its runtime copy rt/ and, last, the drive marker). The helper removes
// itself only when nothing is left. Otherwise it stays and tries again every hour: for an app that could not be
// removed, until it is (its tile needs the manager; installing the manager again also brings it back under it); for
// USB data on a drive that is not plugged in, for up to 7 days, since files on an unplugged drive harm nothing.
// ES5 only: webOS 4.4's Node is 0.12.
var Service = require('webos-service');
var cp = require('child_process');
var fs = require('fs');
var path = require('path');
var ID = 'io.github.sarahahzub.webosatl.clean.service';
var SELF_APP = 'io.github.sarahahzub.webosatl.clean';
var MANAGER = 'io.github.sarahahzub.webosatl';
var MKIND = MANAGER + '.service.alive:1';
var AKIND = ID + '.apps:1';
var PREFIX = 'io.github.sarahahzub.webosatl.app.';
var APPS_DIR = '/media/developer/apps/usr/palm/applications';
var USB_ROOT = '/tmp/usb';
var USB_DIR = 'webosatl';
var USB_ID_FILE = '.webosatl-id';
var RETRY_NAME = 'webosatl-uninstall-cleanup-retry';
var GIVE_UP_MS = 7 * 24 * 3600 * 1000;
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

// an hourly retry while something is left; replaced, so there is never more than one
function armRetry(cb) {
	S.call('luna://com.palm.activitymanager/create', {
		start: true, replace: true,
		activity: {
			name: RETRY_NAME, description: 'ATL WebOS: finish removing what the uninstall cleanup could not remove yet',
			type: { background: true, persist: true },
			schedule: { interval: '1h' },
			callback: { method: 'luna://' + ID + '/retry', params: {} }
		}
	}, function (r) { log('create retry activity ' + JSON.stringify(r.payload)); cb(); });
}

function cancelRetry(cb) {
	S.call('luna://com.palm.activitymanager/cancel', { activityName: RETRY_NAME }, function () { cb(); });
}

// the cleanup's state in this service's private kind: {apps: [...], usb: bool, since: ms or 0}. One object with a fixed
// _id, replaced in place, so a failed write leaves the previous state as it was. db8 takes a caller's _id only up to
// 16 characters ("db: Invalid _id length"): the 20-character 'webosatl-clean-state' never saved, so the helper kept
// no app list on any TV and only the apps folder told it what to remove.
var STATE_ID = 'atlcleanstate1';
function saveState(st, cb) {
	S.call('luna://com.palm.db/putKind', { id: AKIND, owner: ID, private: true, indexes: [{ name: 'k', props: [{ name: 'k' }] }] }, function (a) {
		// db8 replaces an existing object only with its current _rev ("_rev must be specified for existing objects")
		S.call('luna://com.palm.db/get', { ids: [STATE_ID] }, function (g) {
			var cur = g.payload && g.payload.returnValue && (g.payload.results || [])[0];
			var o = { _id: STATE_ID, _kind: AKIND, k: 'apps', apps: st.apps, usb: !!st.usb, since: st.since || 0 };
			if (cur && cur._rev !== undefined)
				o._rev = cur._rev;
			S.call('luna://com.palm.db/put', { objects: [o] }, function (p) {
				var ok = p.payload && p.payload.returnValue;
				if (!ok)
					log('saving the state failed (' + JSON.stringify(p.payload) + '): the previous state stays');
				cb(a.payload, p.payload);
			});
		});
	});
}

// cb(state) with the saved state, cb(null) when there is none, cb(undefined) when the lookup failed
function loadState(cb) {
	S.call('luna://com.palm.db/find', { query: { from: AKIND } }, function (r) {
		var p = r.payload || {};
		if (!p.returnValue) { cb(undefined); return; }
		var res = p.results || [];
		if (!res.length) { cb(null); return; }
		var o = res[0];
		res.forEach(function (x) { if (x._id === STATE_ID) o = x; });
		cb({ apps: Array.isArray(o.apps) ? o.apps : [], usb: !!o.usb, since: o.since || 0 });
	});
}

function lunaPub(uri, params, waitMs, cb) {
	cp.execFile('/usr/bin/luna-send-pub', ['-n', '1', '-w', String(waitMs), uri, JSON.stringify(params)],
		{ timeout: waitMs + 10000 }, function (e, so, se) { cb(e, String(so || '') + String(se || '')); });
}

// true only when the app is confirmed gone: the apps folder can be listed and has no folder of it, or webOS answers
// that it does not know the app. Any error (an unreadable folder, a failed or odd answer) counts as still there.
function isGone(id, cb) {
	var names = null;
	try { names = fs.readdirSync(APPS_DIR); } catch (e) { names = null; }
	if (names) { cb(names.indexOf(id) < 0); return; }
	lunaPub('luna://com.webos.applicationManager/getAppInfo', { id: id }, 10000, function (e, out) {
		cb(!e && /"returnValue"\s*:\s*false/.test(out) && /not (found|exist|installed)|no such app|unknown app/i.test(out));
	});
}

// close, remove and check one app; up to three tries, 15 s apart
function removeApp(id, cb) {
	var tries = 0;
	var attempt = function () {
		tries++;
		lunaPub('luna://com.webos.applicationManager/dev/closeByAppId', { id: id }, 10000, function () {
			lunaPub('luna://com.webos.appInstallService/dev/remove', { id: id }, 60000, function (e, out) {
				log('dev/remove ' + id + ' (try ' + tries + '): ' + (e ? e.message + ' ' : '') + out.replace(/\s+/g, ' ').slice(-300));
				var check = function (n) {
					isGone(id, function (gone) {
						if (gone) { cb(true); return; }
						if (n > 0) { setTimeout(function () { check(n - 1); }, 3000); return; }
						if (tries < 3) { setTimeout(attempt, 15000); return; }
						cb(false);
					});
				};
				check(10);
			});
		});
	};
	attempt();
}

// deletes p (missing is fine); any other error is thrown to the caller
function removeTree(p) {
	var st;
	try { st = fs.lstatSync(p); } catch (e) { if (e.code === 'ENOENT') return; throw e; }
	if (st.isDirectory() && !st.isSymbolicLink()) {
		fs.readdirSync(p).forEach(function (n) { removeTree(path.join(p, n)); });
		fs.rmdirSync(p);
	} else {
		fs.unlinkSync(p);
	}
}

// <USB_ROOT>/<device>/<partition>/webosatl folders carrying the manager's drive marker, and the paths that could not
// be read. A missing USB_ROOT, device or marker is a confirmed absence; any other error is "not known yet".
function usbDirs() {
	var out = [], errors = [];
	var ls = function (p) {
		try { return fs.readdirSync(p); } catch (e) { if (e.code !== 'ENOENT') errors.push(p + ' (' + e.code + ')'); return []; }
	};
	ls(USB_ROOT).forEach(function (dev) {
		ls(path.join(USB_ROOT, dev)).forEach(function (part) {
			var d = path.join(USB_ROOT, dev, part, USB_DIR);
			try { fs.lstatSync(path.join(d, USB_ID_FILE)); out.push(d); }
			catch (e) { if (e.code !== 'ENOENT' && e.code !== 'ENOTDIR') errors.push(d + ' (' + e.code + ')'); }
		});
	});
	return { dirs: out, errors: errors };
}

// what the manager made in a marked webosatl folder: every app's folder, the runtime copy and the marker; the folder
// itself if that empties it (anything else in it is the user's and stays). The manager is gone, so this is all of
// its data, whichever pass removed the apps. Returns the number of drives found and what could not be deleted.
function cleanUsb() {
	var found = usbDirs(), dirs = found.dirs, left = found.errors.slice();
	dirs.forEach(function (d) {
		var names = null, before = left.length;
		try { names = fs.readdirSync(d); } catch (e) { left.push(d + ' (' + e.code + ')'); }
		names = names || [];
		names.filter(function (n) { return n.indexOf(PREFIX) === 0 || n === 'rt'; }).forEach(function (n) {
			var p = path.join(d, n);
			try { removeTree(p); } catch (e) { left.push(p + ' (' + e.code + ')'); }
		});
		// the marker goes last, and only when its folders went: the next pass finds the drive by it
		if (left.length === before) {
			try { removeTree(path.join(d, USB_ID_FILE)); } catch (e) { left.push(path.join(d, USB_ID_FILE) + ' (' + e.code + ')'); }
			try {
				if (!fs.readdirSync(d).length)
					fs.rmdirSync(d);
			} catch (e) {}
		}
		log('USB ' + d + ': ' + (left.length > before ? 'left ' + left.slice(before).join(', ') : 'cleaned'));
	});
	return { drives: dirs.length, left: left };
}

function removeSelf() {
	cancelRetry(function () {
		setTimeout(function () { lunaPub('luna://com.webos.appInstallService/dev/remove', { id: SELF_APP }, 60000, function () {}); }, 2000);
	});
}

// the manager's apps webOS knows now, whatever the saved list says (it can miss an app installed just before the
// uninstall, if the manager could not save the list in time): the apps folder, and webOS's own app list.
// cb(found, ok): ok is false when neither could be read, and then the list is not known to be complete.
function discoverApps(cb) {
	var found = [], ok = false;
	var add = function (id) { if (id.indexOf(PREFIX) === 0 && /^[A-Za-z0-9._]+$/.test(id) && found.indexOf(id) < 0) found.push(id); };
	try { fs.readdirSync(APPS_DIR).forEach(add); ok = true; } catch (e) {}
	lunaPub('luna://com.webos.applicationManager/listApps', {}, 20000, function (e, out) {
		if (!e && /"returnValue"\s*:\s*true/.test(out) && /"apps"\s*:/.test(out)) {
			ok = true;
			var re = /"id"\s*:\s*"([^"]+)"/g, m;
			while ((m = re.exec(out)) !== null)
				add(m[1]);
		}
		cb(found, ok);
	});
}

// one pass over what is left: apps, then USB. Done -> the helper goes; otherwise it stays and retries.
function cleanup(st0) {
	discoverApps(function (more, known) {
		var apps = st0.apps.slice();
		more.forEach(function (id) { if (apps.indexOf(id) < 0) apps.push(id); });
		if (apps.length > st0.apps.length)
			log('found ' + (apps.length - st0.apps.length) + ' app(s) of the manager the saved list did not have');
		if (!known)
			log('the installed apps could not be listed: this pass is not the last one');
		cleanupPass({ apps: apps, usb: st0.usb, since: st0.since, unknown: !known });
	});
}

function cleanupPass(st) {
	// the 7 days count from the first pass that could list the installed apps
	var since = st.since || (st.unknown ? 0 : Date.now());
	log('cleanup pass: ' + st.apps.length + ' apps, USB data ' + (st.usb ? 'expected' : 'not expected'));
	var failed = [], removed = [], i = 0;
	var next = function () {
		if (i < st.apps.length) {
			var id = st.apps[i++];
			removeApp(id, function (ok) { (ok ? removed : failed).push(id); next(); });
			return;
		}
		var usb = { drives: 0, left: [] };
		try { usb = cleanUsb(); } catch (e) { log('USB cleanup: ' + e); }
		// USB data is done once a marked drive was cleaned and nothing could not be read or deleted
		var usbPending = st.usb && (usb.drives === 0 || usb.left.length > 0);
		if (!failed.length && !usbPending && !st.unknown) {
			log('all removed: the helper removes itself');
			removeSelf();
			return;
		}
		// files on a USB drive harm nothing once the apps are gone, so after 7 days of trying (the drive unplugged, or
		// unreadable from here) the helper stops; an app that is still installed is never given up
		if (!failed.length && !st.unknown && Date.now() - since > GIVE_UP_MS) {
			log('USB data not removed after 7 days (' + (usb.left.join(', ') || 'no drive with the marker plugged in') + '): the helper removes itself');
			removeSelf();
			return;
		}
		log('left for the next try: apps ' + (failed.join(', ') || 'none') + (usbPending ? '; USB data (' + (usb.left.join(', ') || 'no drive with the marker plugged in') + ')' : ''));
		saveState({ apps: failed, usb: usbPending, since: since }, function () { armRetry(function () {}); });
	};
	next();
}

S.register('arm', function (m) {
	var p0 = m.payload || {};
	var apps = (Array.isArray(p0.apps) ? p0.apps : []).filter(function (a) { return typeof a === 'string' && a.indexOf(PREFIX) === 0; });
	// only watch a marker that is there: a watch on a missing kind fails at once, which fires the trigger, and
	// "fired" would then read the missing kind as an uninstalled manager
	S.call('luna://com.palm.db/find', { query: { from: MKIND } }, function (r) {
		var p = r.payload || {};
		if (!p.returnValue || !p.results || !p.results.length) {
			m.respond({ returnValue: false, errorText: 'the manager marker is not there (' + (p.errorCode || 'empty') + '): not armed' });
			return;
		}
		saveState({ apps: apps, usb: !!p0.usb, since: 0 }, function (kind, put) {
			arm(function (act) { m.respond({ returnValue: !!(act && act.returnValue && put && put.returnValue), apps: apps.length, usb: !!p0.usb, kind: kind, put: put, activity: act }); });
		});
	});
});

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
		loadState(function (st) {
			if (st === undefined) {
				log('the helper state could not be read: nothing done, the retry tries again');
				armRetry(function () {});
				return;
			}
			if (!st) {
				log('marker gone but never armed with it: nothing removed');
				return;
			}
			cleanup(st);
		});
	});
	m.respond({ returnValue: true });
});

S.register('retry', function (m) {
	var act = (m.payload && m.payload.$activity) || {};
	if (act.activityId)
		S.call('luna://com.palm.activitymanager/complete', { activityId: act.activityId, restart: true }, function () {});
	S.call('luna://com.palm.db/find', { query: { from: MKIND } }, function (r) {
		var p = r.payload || {};
		if (p.returnValue) { // the manager is back (installed again): it owns its apps again
			log('retry: the manager is installed again: retry stopped');
			cancelRetry(function () {});
			return;
		}
		if (p.errorCode !== -3970) { // not a clear "kind not registered": try again at the next hour
			log('retry: the marker lookup failed (' + (p.errorCode || '?') + '): nothing done this time');
			return;
		}
		loadState(function (st) {
			if (st === undefined)
				log('retry: the helper state could not be read: nothing done this time');
			else if (st)
				cleanup(st);
			else
				removeSelf();
		});
	});
	m.respond({ returnValue: true });
});
