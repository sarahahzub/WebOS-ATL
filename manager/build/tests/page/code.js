// code.js: the link field also takes a Downloader code. It shows where the code leads and downloads only after OK.
const { chromium } = require('playwright');
(async () => {
  const b = await chromium.launch();
  const p = await b.newPage({ viewport: { width: 420, height: 900 } });
  const errs = []; p.on('pageerror', e => errs.push(e.message));
  let asked = [], accept = true, bad = 0;
  p.on('dialog', d => { asked.push(d.message()); return accept ? d.accept() : d.dismiss(); });
  await p.goto('http://127.0.0.1:8765/');
  await p.waitForSelector('.app .head');
  const posts = async () => (await (await p.request.post('http://127.0.0.1:8765/api/posts')).json())
    .filter(x => /^\/api\/(code|url)$/.test(x[0])).map(x => x[0].slice(5) + ' ' + Object.values(JSON.parse(x[1]))[0]);
  const APK = 'https://example.com/app.apk', PAGE = 'https://example.com/list?a=1&b=<b>';
  for (const [text, ok, want, message] of [
    ['1234567', true, ['code 1234567', 'url ' + APK], 'installed (mock)'],
    [' 123 4567 ', true, ['code 1234567', 'url ' + APK], 'installed (mock)'],
    ['aftv.news/1234567', true, ['code 1234567', 'url ' + APK], 'installed (mock)'],
    ['https://go.aftvnews.com/1234567/', true, ['code 1234567', 'url ' + APK], 'installed (mock)'],
    ['1234567', false, ['code 1234567'], ''],
    ['999', true, ['code 999'], 'Code 999 does not exist (mock)'],
    ['28', true, ['code 28', 'url ' + PAGE], 'a web page (mock) Open the page'],
    [APK, true, ['url ' + APK], 'installed (mock)'],
    ['example.com/app.apk', true, [], 'Downloader code'],
    ['', true, [], 'Downloader code']]) {
    const before = (await posts()).length; asked = []; accept = ok;
    await p.fill('#url', text); await p.click('#go');
    await p.waitForTimeout(250);
    const sent = (await posts()).slice(before), msg = await p.textContent('#msg');
    const shown = !want[0] || !want[0].startsWith('code') || want[0] === 'code 999' ? asked.length === 0
      : asked.length === 1 && asked[0].includes(want[0] === 'code 28' ? PAGE : APK);
    const good = JSON.stringify(sent) === JSON.stringify(want) && (message ? msg.includes(message) : msg === '') && shown
      && await p.isEnabled('#go');
    console.log((good ? 'PASS ' : 'FAIL ') + JSON.stringify(text) + (ok ? '' : ' cancelled') + ': ' + sent.join(', ') + ' | ' + msg);
    if (!good) bad++;
    if (text === '28') {
      const href = await p.getAttribute('#msg a', 'href');
      if (href !== PAGE) { console.log('FAIL link', href); bad++; }
      await p.screenshot({ path: 'code.png' });
    }
  }
  if (errs.length) { console.log('FAIL page errors', errs); bad++; }
  await b.close();
  process.exit(bad ? 1 : 0);
})();
