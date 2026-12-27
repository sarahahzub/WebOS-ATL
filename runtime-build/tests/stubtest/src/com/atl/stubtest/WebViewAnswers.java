package com.atl.stubtest;

import android.content.Context;
import android.graphics.Bitmap;
import android.os.Build;
import android.webkit.RenderProcessGoneDetail;
import android.webkit.ValueCallback;
import android.webkit.WebView;
import android.webkit.WebViewClient;

/** A page that no web engine can load: the app gets Android's answers for it. */
@SuppressWarnings({"rawtypes", "unchecked"}) /* d8 8.2.2 fails on the bridge method of ValueCallback<String> */
final class WebViewAnswers extends WebViewClient implements ValueCallback {
	private final StringBuilder calls = new StringBuilder();
	private final WebView view;
	private int sdkInGone;

	WebViewAnswers(Context context) {
		view = new WebView(context);
		view.setWebViewClient(this);
		view.loadUrl("https://example.invalid/page");
		view.evaluateJavascript("1+1", this);
	}

	@Override public void onPageStarted(WebView v, String url, Bitmap icon) { calls.append("started "); }
	@Override public void onReceivedError(WebView v, int code, String text, String url) { calls.append("error ").append(url).append(' '); }
	@Override public void onPageFinished(WebView v, String url) { calls.append("finished "); }
	@Override public boolean onRenderProcessGone(WebView v, RenderProcessGoneDetail d) {
		calls.append(d.didCrash() ? "crashed " : "gone ");
		sdkInGone = Build.VERSION.SDK_INT; /* Android makes this call from 8 on, the app here accepts 6 */
		return true;
	}
	@Override public void onReceiveValue(Object value) { calls.append("script=").append(value).append(' '); }

	void check() {
		String s = calls.toString();
		int error = s.indexOf("error https://example.invalid/page"), finished = s.indexOf("finished"), gone = s.indexOf("gone");
		MainActivity.check("webview-page-answers", s.indexOf("started") >= 0 && error > s.indexOf("started") && finished > error && gone > finished && s.indexOf("gone", gone + 1) < 0, s);
		MainActivity.check("webview-script-answers", s.contains("script=null"), s);
		MainActivity.check("webview-gone-from-android-8", sdkInGone >= 26 && Build.VERSION.SDK_INT == 23, sdkInGone + ", then " + Build.VERSION.SDK_INT);
		view.destroy();
	}
}
