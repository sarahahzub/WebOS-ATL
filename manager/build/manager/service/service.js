// io.github.sarahahzub.webosatl.service: the uninstall marker of the ATL WebOS manager.
// "arm" keeps one object in a DB8 kind marked private, owned by this service: webOS deletes the kind when the
// manager is uninstalled (not when it is updated), and the cleanup helper (io.github.sarahahzub.webosatl.clean)
// watches it through the Activity Manager, so the manager's uninstall starts the helper, which then removes the
// manager's Android apps. Tested on an LG webOS 10.3.2 TV.
var Service = require('webos-service');
var ID = 'io.github.sarahahzub.webosatl.service';
var KIND = ID + '.alive:1';
var HELPER = 'io.github.sarahahzub.webosatl.clean.service';
var S = new Service(ID);

// On a cold start, a pending LS2 reply may leave no referenced Node handles.
// An Activity Manager hold alone cannot prevent Node exiting in that gap.
// Keep the loop alive only until the reply, bounded if the bus goes away.
function callWhileActive(uri, params, cb) {
	var pending = setTimeout(function () {}, 30000);
	try {
		S.call(uri, params, function (r) {
			clearTimeout(pending);
			cb(r);
		});
	} catch (e) {
		clearTimeout(pending);
		throw e;
	}
}

S.register('arm', function (m) {
	var r = {};
	callWhileActive('luna://com.palm.db/putKind', { id: KIND, owner: ID, private: true, indexes: [{ name: 'alive', props: [{ name: 'alive' }] }] }, function (a) {
		r.putKind = a.payload;
		callWhileActive('luna://com.palm.db/putPermissions', { permissions: [{ type: 'db.kind', object: KIND, caller: HELPER, operations: { read: 'allow' } }] }, function (b) {
			r.putPermissions = b.payload;
			callWhileActive('luna://com.palm.db/find', { query: { from: KIND } }, function (c) {
				var have = c.payload && c.payload.results ? c.payload.results.length : 0;
				if (have > 0) {
					r.marker = 'present';
					m.respond({ returnValue: !!(a.payload && a.payload.returnValue), result: r });
					return;
				}
				callWhileActive('luna://com.palm.db/put', { objects: [{ _kind: KIND, alive: true }] }, function (d) {
					r.put = d.payload;
					m.respond({ returnValue: !!(d.payload && d.payload.returnValue), result: r });
				});
			});
		});
	});
});
