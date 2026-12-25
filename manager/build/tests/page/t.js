const assert = require('node:assert/strict');
const { chromium } = require('playwright');
const SUM = 'ATL WebOS 0.2.107 summary\napp: Zoomi (com.vixi.zoomi)\nlast run: exit 0 after 41 s\nline with <tags> & quotes "x"\n';
(async () => {
  const b = await chromium.launch();
  for (const mode of ['secure', 'plain-http']) {
    const ctx = await b.newContext({ viewport: { width: 420, height: 900 } });
    await ctx.grantPermissions(['clipboard-read', 'clipboard-write'], { origin: 'http://127.0.0.1:8765' });
    const p = await ctx.newPage();
    if (mode === 'plain-http') await p.addInitScript(() => Object.defineProperty(window, 'isSecureContext', { get: () => false }));
    const errs = []; p.on('pageerror', e => errs.push(e.message));
    await p.goto('http://127.0.0.1:8765/');
    await p.waitForSelector('.app .head');
    await p.click('.app .head');
    await p.click('text=Copy summary');
    await p.waitForFunction(() => !document.getElementById('sumwrap').hidden);
    await p.waitForFunction(() => document.querySelector('#sumbox').value.length > 0);
    const r1 = await p.evaluate(() => ({ msg: document.getElementById('rmsg').textContent, title: document.getElementById('sumtitle').textContent,
      box: document.getElementById('sumbox').value }));
    await p.evaluate(() => navigator.clipboard.writeText('cleared'));
    await p.click('#sumcopy');
    await p.waitForFunction(() => document.querySelector('#sumcopy').textContent === 'Copied');
    const btn = await p.textContent('#sumcopy');
    const clip = await p.evaluate(() => navigator.clipboard.readText());
    console.log(mode, '| msg:', r1.msg, '| title:', r1.title, '| box ok:', r1.box === SUM, '| after Copy tap button:', btn, '| clipboard ok:', clip === SUM, '| errors:', errs.length);
    assert.equal(r1.box, SUM);
    assert.equal(clip, SUM);
    await p.waitForFunction(() => document.querySelector('#sumcopy').textContent === 'Copy');
    console.log(mode, '| button text later:', await p.textContent('#sumcopy'));
    if (mode === 'plain-http') { await (await p.$('#sumwrap')).scrollIntoViewIfNeeded(); await p.screenshot({ path: 'shot.png' }); }
    await p.click('text=Hide');
    assert.equal(await p.isHidden('#sumwrap'), true);
    // a TV takes its time: both buttons say so at once, and a failure names its reason
    await p.route('**/api/summary*', async r => { await new Promise(f => setTimeout(f, 500)); await r.fulfill({ status: 500, body: 'no room' }); });
    await p.click('text=Copy summary');
    assert.match(await p.textContent('#rmsg'), /^Making the summary/);
    await p.waitForFunction(() => document.getElementById('rmsg').textContent === 'Could not get the summary: no room');
    await p.route('**/api/report*', r => r.fulfill({ status: 204 }));
    await p.click('text=Get report');
    assert.match(await p.textContent('#rmsg'), /^Making the report/);
    assert.deepEqual(errs, []);
    await ctx.close();
  }
  await b.close();
})().catch(e => { console.error('TEST ERROR', e.message); process.exit(1); });
