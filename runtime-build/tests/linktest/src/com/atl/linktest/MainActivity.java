package com.atl.linktest;

import android.app.Activity;
import android.graphics.Bitmap;
import android.os.Bundle;
import android.os.Handler;
import android.util.Log;
import android.webkit.CookieManager;
import android.webkit.ValueCallback;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebView;
import android.webkit.WebViewClient;

/** linktest: a page hands a link to the app's own scheme (atltest://...?code=N) back to the app, as a sign-in page
 * does with its OAuth redirect. Android's WebView asks shouldOverrideUrlLoading, and when the app lets it load,
 * calls onPageStarted with that URL (an app's sign-in SDK reads its code there) and onReceivedError (ERROR_UNSUPPORTED_SCHEME).
 * Five cases, one after the other:
 *   1 js:       a page sets location.href to atltest://js?code=1; the app lets it load (reads it in onPageStarted)
 *   2 redirect: http://127.0.0.1:18765/redir answers 302 with atltest://redirect?code=2 (a server redirect, as a
 *               sign-in page does; linkredir.py serves it on the TV, fakecbe.py stands in for it on the harness)
 *   3 override: as 1 (code=3), but shouldOverrideUrlLoading returns true: nothing else may follow
 *   4 cookies:  when the page /cookies has finished, CookieManager has its cookies, HttpOnly ones too, as an app reads
 *               its sign-in; removeAllCookies then leaves none
 *   5 churn:    a page that gets new cookies all the time: getCookie answers every time, and the engine can go on writing
 * Every callback is logged as "LK ..."; the end is "LK RESULT case=<n> PASS|FAIL ..." per case. */
public class MainActivity extends Activity {
	static void log(String s) {
		Log.i("LinkTest", s);
		System.out.println("LK " + s);
	}

	WebView web;
	Handler h = new Handler();
	int stage = 0;
	boolean override;
	String seenOverride, seenStarted;
	int errors, appLinkStarts;

	static String page(int code) {
		return "<html><body style='background:#123;color:#fff;font:40px sans-serif'>linktest case " + code +
		       "<script>setTimeout(function(){location.href='atltest://js?code=" + code + "&state=s" + code + "';},1200);</script>" +
		       "</body></html>";
	}

	@Override
	protected void onCreate(Bundle b) {
		super.onCreate(b);
		web = new WebView(this);
		web.getSettings().setJavaScriptEnabled(true);
		web.setWebViewClient(new WebViewClient() {
			@Override
			public boolean shouldOverrideUrlLoading(WebView v, WebResourceRequest r) {
				String u = r.getUrl().toString();
				log("shouldOverrideUrlLoading " + u + " main=" + r.isForMainFrame() + " -> " + (override && u.startsWith("atltest:")));
				if (u.startsWith("atltest:"))
					seenOverride = u;
				return override && u.startsWith("atltest:");
			}
			@Override
			public void onPageStarted(WebView v, String u, Bitmap f) {
				log("onPageStarted " + u);
				if (u != null && u.startsWith("atltest:")) {
					seenStarted = u;
					appLinkStarts++;
				}
			}
			@Override
			public void onPageFinished(WebView v, String u) {
				log("onPageFinished " + u);
				if (stage == 4 && u.endsWith("/cookies"))
					cookies(u);
				if (u.endsWith("/churn"))
					churn(u);
			}
			@Override
			public void onReceivedError(WebView v, WebResourceRequest r, WebResourceError e) {
				log("onReceivedError " + r.getUrl() + " " + e.getErrorCode() + " " + e.getDescription());
				if (r.getUrl().toString().startsWith("atltest:"))
					errors++;
			}
		});
		setContentView(web);
		log("READY");
		h.postDelayed(new Runnable() { public void run() { next(); } }, 1500);
	}

	void cookies(final String u) {
		long t = System.currentTimeMillis();
		final String c = CookieManager.getInstance().getCookie(u);
		final long ms = System.currentTimeMillis() - t;
		t = System.currentTimeMillis();
		final boolean same = c != null && c.equals(CookieManager.getInstance().getCookie(u));
		final long again = System.currentTimeMillis() - t;  // nothing new: no long wait for the engine
		CookieManager.getInstance().removeAllCookies(new ValueCallback<Boolean>() {
			@Override
			public void onReceiveValue(Boolean gone) {
				String after = CookieManager.getInstance().getCookie(u);
				boolean ok = same && c.contains("sid=new-1") && c.contains("old=old-2") && c.contains("lg=old-2") && !c.contains("=no") && gone && after == null;
				log("RESULT case=4 " + (ok ? "PASS" : "FAIL") + " cookies=" + c + " in " + ms + " ms, again in " + again + " ms, removed=" + gone + " after=" + after);
			}
		});
	}

	/* five seconds of reading against the engine's writing; then the engine must still be able to remove them all */
	void churn(final String u) {
		new Thread() {
			@Override
			public void run() {
				int n = 0, bad = 0;
				long longest = 0, end = System.currentTimeMillis() + 5000;
				java.util.HashSet<String> all = new java.util.HashSet<String>();
				while (System.currentTimeMillis() < end) {
					long t = System.currentTimeMillis();
					String c = CookieManager.getInstance().getCookie(u);
					longest = Math.max(longest, System.currentTimeMillis() - t);
					n++;
					String[] ab = c == null ? new String[0] : c.replaceAll("[^0-9;]", "").split(";");
					if (ab.length != 2 || Math.abs(Integer.parseInt(ab[0]) - Integer.parseInt(ab[1])) > 1)
						bad++;
					else
						all.add(c);
				}
				final String s = n + " reads, " + bad + " bad, " + all.size() + " different, longest " + longest + " ms";
				final boolean ok = n >= 20 && bad == 0 && all.size() > n / 4 && longest < 1500;
				h.post(new Runnable() {
					public void run() {
						CookieManager.getInstance().removeAllCookies(new ValueCallback<Boolean>() {
							@Override
							public void onReceiveValue(Boolean gone) {
								log("RESULT case=5 " + (ok && gone ? "PASS " : "FAIL ") + s + ", removed=" + gone);
							}
						});
					}
				});
			}
		}.start();
	}

	void next() {
		if (stage > 0 && stage < 4) {
			String want = "atltest://" + (stage == 2 ? "redirect" : "js") + "?code=" + stage;
			boolean ok = seenOverride != null && seenOverride.startsWith(want) &&
			             (override ? seenStarted == null && errors == 0 : seenStarted != null && seenStarted.startsWith(want) && appLinkStarts == 1);
			log("RESULT case=" + stage + " " + (ok ? "PASS" : "FAIL") + " override=" + seenOverride + " started=" + seenStarted +
			    " starts=" + appLinkStarts + " errors=" + errors);
		}
		stage++;
		seenOverride = seenStarted = null;
		errors = appLinkStarts = 0;
		override = stage == 3;
		if (stage == 1 || stage == 3) {
			log("case " + stage + ": page sets location.href");
			web.loadDataWithBaseURL("https://linktest.invalid/", page(stage), "text/html", "utf-8", null);
		} else if (stage == 2) {
			log("case 2: server redirect");
			web.loadUrl("http://127.0.0.1:18765/redir");  // a local server answering 302 atltest://redirect?code=2 (linkredir.py)
		} else if (stage == 4) {
			log("case 4: cookies");
			web.loadUrl("http://127.0.0.1:18765/cookies");
		} else if (stage == 5) {
			log("case 5: cookies that change all the time");
			web.loadUrl("http://127.0.0.1:18765/churn");
		} else {
			log("DONE");
			return;
		}
		h.postDelayed(new Runnable() { public void run() { next(); } }, 9000);
	}
}
