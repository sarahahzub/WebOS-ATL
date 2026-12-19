// upload.js: the page's file picker takes APKs and bundles (.apk, .apks, .xapk, .apkm) and sends them to /api/upload;
// another file type is refused on the page with a message. Also checks the app card has no WebView row any more.
const { chromium } = require('playwright');
(async () => {
  const b = await chromium.launch();
  const p = await b.newPage();
  await p.goto('http://127.0.0.1:8765/');
  await p.waitForSelector('#file', { state: 'attached' });
  let bad = 0;
  const posted = async () => (await (await p.request.post('http://127.0.0.1:8765/api/posts')).json())
    .filter(x => x[0].startsWith('/api/upload')).map(x => decodeURIComponent(x[0].split('name=')[1]));
  for (const name of ['app.apk', 'bundle.apks', 'pure.xapk', 'mirror.apkm', 'bundle.zip', 'convert.aab', 'notes.txt']) {
    await p.setInputFiles('#file', { name, mimeType: name.endsWith('.txt') ? 'text/plain' : '', buffer: Buffer.from('PK\x03\x04') });
    const want = !/\.(txt|aab)$/.test(name);
    const expected = want ? 'installed (mock)' : name.endsWith('.aab') ? 'Convert' : 'not an APK or bundle';
    await p.waitForFunction(t => document.querySelector('#msg').textContent.includes(t), expected);
    const msg = await p.textContent('#msg');
    const sent = (await posted()).includes(name);
    const ok = sent === want && msg.includes(expected);
    console.log((ok ? 'PASS ' : 'FAIL ') + name + ': sent=' + sent + ' msg="' + msg + '"');
    if (!ok) bad++;
  }
  await p.click('.app .head');
  const row = await p.$$eval('.row2 .lbl', l => l.map(x => x.textContent));
  const noWv = !row.includes('WebView');
  console.log((noWv ? 'PASS' : 'FAIL') + ' app card rows: ' + row.join(', '));
  if (!noWv) bad++;
  await b.close();
  process.exit(bad ? 1 : 0);
})();
