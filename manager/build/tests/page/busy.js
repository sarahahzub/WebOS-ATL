// busy.js: work this page did not start (another phone, or the manager preparing apps after an update) turns Install
// off only while it lasts, also when it begins right after this page's own install.
const { chromium } = require('playwright');
(async () => {
  const b = await chromium.launch();
  const p = await b.newPage();
  let busy = 'preparing A after the update', bad = 0;
  await p.route('**/api/state', async r => { const x = await r.fetch(); await r.fulfill({ json: { ...await x.json(), busy } }); });
  const look = async (name, off, text) => {
    const now = [await p.isDisabled('#go'), await p.isVisible('#prog') ? await p.textContent('#pt') : ''];
    const ok = now[0] === off && now[1] === text;
    console.log((ok ? 'PASS ' : 'FAIL ') + name + ': Install ' + (now[0] ? 'off' : 'on') + ' "' + now[1] + '"'); if (!ok) bad++;
  };
  await p.goto('http://127.0.0.1:8765/'); await p.waitForTimeout(500);
  await look('opened during other work', true, 'Busy: preparing A after the update');
  busy = 'preparing B after the update'; await p.waitForTimeout(3300);
  await look('the next app', true, 'Busy: preparing B after the update');
  busy = ''; await p.waitForTimeout(3300);
  await look('it ended', false, '');
  busy = 'preparing C after the update';
  await p.fill('#url', 'https://example.com/app.apk'); await p.click('#go'); await p.waitForTimeout(600);
  await look('begins right after an own install', true, 'Busy: preparing C after the update');
  busy = ''; await p.waitForTimeout(3300);
  await look('it ended', false, '');
  // an own install is not cut short by a state that says idle
  await p.route('**/api/url', async r => { await new Promise(f => setTimeout(f, 4000)); await r.continue(); });
  await p.click('#go'); await p.waitForTimeout(3500);
  await look('own install running', true, 'Downloading and installing...');
  await p.waitForTimeout(1200); await look('own install done', false, '');
  await b.close(); process.exit(bad ? 1 : 0);
})();
