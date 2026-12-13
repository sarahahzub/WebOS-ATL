package com.atl.linktest;

import android.app.Activity;
import android.graphics.Bitmap;
import android.os.Bundle;
import android.os.Handler;
import android.util.Log;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebView;
import android.webkit.WebViewClient;

/** linktest: a page hands a link to the app's own scheme (atltest://...?code=N) back to the app, as a sign-in page
 * does with its OAuth redirect. Android's WebView asks shouldOverrideUrlLoading, and when the app lets it load,
 * calls onPageStarted with that URL (an app's sign-in SDK reads its code there) and onReceivedError (ERROR_UNSUPPORTED_SCHEME).
 * Three cases, one after the other:
 *   1 js:       a page sets location.href to atltest://js?code=1; the app lets it load (reads it in onPageStarted)
 *   2 redirect: http://127.0.0.1:18765/redir answers 302 with atltest://redirect?code=2 (a server redirect, as a
 *               sign-in page does; linkredir.py serves it on the TV, fakecbe.py stands in for it on the harness)
 *   3 override: as 1 (code=3), but shouldOverrideUrlLoading returns true: nothing else may follow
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
			public void onPageFinished(WebView v, String u) { log("onPageFinished " + u); }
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

	void next() {
		if (stage > 0) {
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
		} else {
			log("DONE");
			return;
		}
		h.postDelayed(new Runnable() { public void run() { next(); } }, 9000);
	}
}
