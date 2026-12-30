/* page.js: the page's side of atlweb.py (WebViews on webOS 3). It is the start page's script and the app's user script
 * (webOSUserScripts/userScript.js), which WebAppMgr runs in every page the app opens, but only after the page's own
 * scripts. ES5: webOS 3 has Chromium 38. @WS@ and @HTTP@ are the helper's addresses, @START@ is our start page. */
(function () {
  if (window !== window.top || window.__atl) return;
  var A = {}, home = location.protocol === 'file:' && location.pathname.slice(-'@START@'.length) === '@START@';
  var ws = null, waiting = [], lost = 0, was = false, shut = false, nav = 0, scripts = [], title;
  var pushes = 0, timer, went = false, pushState = history.pushState, close = window.close;
  var WS = '@WS@', HTTP = '@HTTP@';  // not in a function that a page can print
  var WEB = {http: 1, https: 1, file: 1, data: 1, about: 1, blob: 1, javascript: 1, chrome: 1};
  Object.defineProperty(window, '__atl', {value: A});

  function say(o) {
    o.nav = nav;
    if (ws && ws.readyState === 1) ws.send(JSON.stringify(o)); else waiting.push(o);
  }
  function connect() {
    try { ws = new WebSocket(WS); } catch (x) { shut = true; return; }  // the page's security policy
    ws.onopen = function () {
      lost = 0;
      was = true;
      shut = false;
      ws.send(JSON.stringify({ev: 'hello', home: home, nav: nav, href: location.href, type: document.contentType,
                              n: history.length, how: performance.navigation.type,
                              hidden: document.hidden}));
      while (waiting.length) ws.send(JSON.stringify(waiting.shift()));
    };
    ws.onmessage = function (e) {
      var m = JSON.parse(e.data);
      if (m.cmd === 'go') go(m);
      if (m.cmd === 'small') smallPage(m);
      if (m.cmd === 'fetch') fetchPage(m);
      if (m.cmd === 'late') { nav = m.nav; scripts = m.scripts; install(); say({ev: 'late'}); }
      if (m.cmd === 'js') run(m.js);
      if (m.cmd === 'addscript') { scripts.push(m.js); run(m.js); }
      if (m.cmd === 'back') history.back();
      if (m.cmd === 'reload') location.reload();
      if (m.cmd === 'close') end();
    };
    ws.onclose = function () {  // the Android app ended, or this page may not connect at all: then it is only shown
      if (++lost > 1 && !was && !home) shut = true;
      if (lost === 9 && !shut) end();
      setTimeout(connect, lost < 9 ? 500 : 3000);
    };
  }
  /* started with keepAlive, the web app only hides when it closes */
  function end() {
    try { PalmSystem.keepAlive(false); } catch (x) {}
    close.call(window);
  }
  /* a new entry in the history, always: for a page that still loads, location.href would only take its place */
  function go(m) {
    try {
      if (!m.replace && !went) pushState.call(history, null, '', location.href);
      went = true;
      location.replace(m.url);
    } catch (x) { location.href = m.url; }
  }
  function run(js) {
    try { (0, eval)(js); } catch (x) { if (window.console) console.error('script of the app: ' + x); }
  }

  /* What Android has before a page's first script (addJavascriptInterface) comes too late from a user script. So the
   * helper opens a small file of the page's site first; from there the page itself is read, put in its place at its own
   * address, and written with our part in front. */
  /* A page written into a text file (/robots.txt) is laid out as one without a doctype. For one on screen it is worth
   * looking for a small error page of the site instead. */
  function smallPage(m) {
    var x = new XMLHttpRequest();
    x.open('GET', m.url);
    x.onerror = function () { say({ev: 'stay'}); };
    x.onload = function () {
      if (x.status >= 400 && x.responseText.length < 30000 && !/<script/i.test(x.responseText) &&
          /html/i.test(x.getResponseHeader('Content-Type') || '')) location.replace(m.url);
      else say({ev: 'stay'});
    };
    x.send();
  }
  function fetchPage(m) {
    var x = new XMLHttpRequest();
    if (document.documentElement) document.documentElement.style.visibility = 'hidden';  // the small file's text
    x.open('GET', m.url);
    x.responseType = 'arraybuffer';
    x.setRequestHeader('Accept', 'text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8');
    x.onerror = function () { say({ev: 'direct', why: 'not readable'}); };
    x.onload = function () {
      var type = x.getResponseHeader('Content-Type') || '', url = x.responseURL || m.url, hash = m.url.indexOf('#'), html;
      if (type && !/html/i.test(type)) return say({ev: 'direct', why: type.slice(0, 60)});
      try {
        html = decode(new Uint8Array(x.response), type);
        if (hash >= 0 && url.indexOf('#') < 0) url += m.url.slice(hash);
        history.replaceState(null, '', url);
      } catch (e) {
        return say({ev: 'direct', why: String(e).slice(0, 120)});
      }
      nav = m.nav;
      scripts = m.scripts;
      document.open('text/html', 'replace');
      document.write(html.replace(/^((?:\s|\ufeff|<!--[\s\S]*?-->)*(?:<!doctype[^>]*>)?)/i,
                                  function (s) { return s + '<script>window.__atl.begin()<\/script>'; }));
      document.close();
    };
    x.send();
  }
  function decode(bytes, type) {
    var set = /charset\s*=\s*["']?([\w.:-]+)/i, m = set.exec(type), head = '', i;
    if (!m) {
      for (i = 0; i < bytes.length && i < 2048; i++) head += String.fromCharCode(bytes[i]);
      m = set.exec(head);
    }
    try { return new TextDecoder(m ? m[1] : 'utf-8').decode(bytes); } catch (e) { return new TextDecoder('utf-8').decode(bytes); }
  }

  /* a link the browser has no handler for (myapp://callback?code=...): the app gets it, as from Android's WebView */
  function appLink(u) {
    var m = /^\s*([a-z][a-z0-9+.-]*):/i.exec(u || '');
    return !!m && !WEB[m[1].toLowerCase()];
  }
  function link(u) { if (shut) location.href = HTTP + 'link?' + encodeURIComponent(u); else say({ev: 'link', url: u}); }
  function pending() { if (A.seen) onChange(A.seen.takeRecords()); }  // frames' links come before what the page does next
  function onClick(e) {
    var a = e.target, u;
    while (a && a.nodeName !== 'A' && a.nodeName !== 'AREA') a = a.parentNode;
    if (!a || !(u = a.getAttribute('href'))) return;
    if (appLink(u)) { e.preventDefault(); link(u); }
    else if (a.target && a.target !== '_self') a.target = '_self';  // one page at a time, as in a WebView
  }
  function onKey(e) {  // BACK goes to the app, whose onBackPressed decides; from a page that cannot ask it, one page back
    if (e.keyCode !== 461 && e.key !== 'GoBack' && e.key !== 'BrowserBack') return;
    e.preventDefault();
    e.stopImmediatePropagation();
    if (e.type !== 'keydown' || e.repeat) return;
    if (shut) history.back(); else say({ev: 'back'});
  }
  /* pages also call their app with an app link in a frame, often several in a row in one frame: every address the frame
   * had counts, also when it is gone again */
  function onChange(records) {
    var frames = [], had = [];
    function entry(f) {
      var i = frames.indexOf(f);
      if (i < 0) { i = frames.push(f) - 1; had.push({added: false, urls: []}); }
      return had[i];
    }
    records.forEach(function (r) {
      if (r.type === 'attributes') {
        if (r.target.nodeName === 'IFRAME') entry(r.target).urls.push(r.oldValue);
        return;
      }
      [].forEach.call(r.addedNodes, function (n) {
        if (n.nodeName === 'IFRAME') entry(n).added = true;
        else if (n.querySelectorAll) [].forEach.call(n.querySelectorAll('iframe'), function (f) { entry(f).added = true; });
      });
    });
    frames.forEach(function (f, i) {
      var urls = had[i].urls.concat(f.getAttribute('src'));
      if (!had[i].added) urls.shift();  // told before
      urls.forEach(function (u) { if (appLink(u)) link(u); });
    });
    if (document.title !== title) say({ev: 'title', title: title = document.title});
  }
  function loaded() {
    if (document.title !== title) say({ev: 'title', title: title = document.title});
    say({ev: 'loaded', href: location.href, n: history.length});
  }

  /* pages that change their address by themselves: BACK has to know */
  function moved(push) {
    pushes += push === 1 ? 1 : 0;
    clearTimeout(timer);
    timer = setTimeout(function () { say({ev: 'moved', push: pushes, n: history.length, href: location.href}); pushes = 0; }, 60);
  }

  /* a document that is opened again loses its listeners; adding one twice changes nothing */
  function listen() {
    window.addEventListener('keydown', onKey, true);
    window.addEventListener('keyup', onKey, true);
    document.addEventListener('click', onClick, true);
    document.addEventListener('visibilitychange', visible);
  }
  function install() {
    listen();
    window.addEventListener('popstate', moved);
    window.addEventListener('hashchange', moved);
    history.pushState = function () { pushState.apply(history, arguments); moved(1); };
    if (A.seen) A.seen.disconnect();
    A.seen = new MutationObserver(onChange);
    A.seen.observe(document, {childList: true, subtree: true, attributes: true, attributeFilter: ['src'],
                              attributeOldValue: true});
    [].forEach.call(document.querySelectorAll('iframe'), function (f) { if (appLink(f.getAttribute('src'))) link(f.getAttribute('src')); });
    if (document.readyState === 'complete') loaded(); else window.addEventListener('load', loaded);
    window.open = function (u) {
      pending();
      if (appLink(u)) link(u); else if (u) location.href = u;
      return window;
    };
    window.close = function () { say({ev: 'close'}); };  // of a page that window.open opened: back to its opener
    window.atlBridge = {call: function (name, arg) {
      var x, body = JSON.stringify(arg === undefined ? null : arg);
      pending();
      if (name !== '__jsr') {
        try {
          x = new XMLHttpRequest();
          x.open('POST', HTTP + 'call/' + encodeURIComponent(name), false);
          x.send(body);
          return x.responseText;
        } catch (e) {}  // this page may not ask: the app still gets the call, without an answer for the page
      }
      say({ev: 'call', name: name, arg: body});
      return null;
    }};
    scripts.forEach(run);
  }
  function visible() { say({ev: 'visible', hidden: document.hidden}); }

  A.begin = function (n, s) {
    if (n) { nav = n; scripts = s; }
    title = undefined;
    install();
    say({ev: 'begin', href: location.href});
    document.addEventListener('DOMContentLoaded', function () { say({ev: 'dom'}); });
  };
  listen();
  if (home) {
    setTimeout(function () {
      if (!was) document.getElementById('text').textContent =
        'ATL WebOS opens this app by itself when an Android app shows a web page.';
    }, 1500);
  }
  connect();
})();
