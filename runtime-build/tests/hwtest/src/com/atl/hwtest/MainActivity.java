package com.atl.hwtest;

import android.animation.TimeAnimator;
import android.app.*;
import android.content.Context;
import android.content.pm.FeatureInfo;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.drawable.*;
import android.hardware.*;
import android.hardware.usb.*;
import android.media.*;
import android.os.*;
import android.text.method.PasswordTransformationMethod;
import android.view.*;
import android.widget.*;
import java.util.*;

/* What an app learns about the TV's hardware, one "HT name: value" line each, and calls that used to throw. */
public class MainActivity extends Activity {
	interface Call { Object run() throws Exception; }

	static void t(String name, Call c) {
		String r;
		try { r = String.valueOf(c.run()); } catch (Throwable e) { r = "THROWS " + e; }
		System.out.println("HT " + name + ": " + r);
	}

	static UsbDevice device;

	static String talk(UsbDeviceConnection c) throws Exception {
		if (c == null)
			return "null";
		UsbInterface video = device.getInterface(0);
		UsbEndpoint in = video.getEndpoint(0), out = video.getEndpoint(1);
		byte[] b = new byte[4];
		String s = "claim " + c.claimInterface(video, false) + " forced " + c.claimInterface(video, true) + " endpoints " + in.getAddress() + "/" + in.getMaxPacketSize() + " " + out.getAddress();
		s += " control " + c.controlTransfer(0xa1, 9, 0, 0, b, 2, 100) + Arrays.toString(b) + " bulk " + c.bulkTransfer(in, b, 4, 100) + Arrays.toString(b) + " out " + c.bulkTransfer(out, b, 1, 2, 100);
		UsbRequest r = new UsbRequest();
		java.nio.ByteBuffer d = java.nio.ByteBuffer.allocate(8);
		s += " request " + r.initialize(c, in) + r.queue(d, 8) + (c.requestWait() == r) + d.position() + Arrays.toString(d.array());
		try { c.requestWait(50); s += " none?"; } catch (java.util.concurrent.TimeoutException e) { s += " then a timeout"; }
		s += " descriptors " + c.getRawDescriptors().length + " released " + c.releaseInterface(video);
		c.close();
		return s + " closed " + c.bulkTransfer(in, b, 4, 100);
	}

	@Override
	protected void onCreate(Bundle b) {
		super.onCreate(b);
		final FrameLayout root = new FrameLayout(this);
		setContentView(root);
		final UsbManager usb = (UsbManager)getSystemService(USB_SERVICE);
		final AudioManager am = (AudioManager)getSystemService(AUDIO_SERVICE);
		final SensorManager sm = (SensorManager)getSystemService(SENSOR_SERVICE);
		t("usb", () -> {
			StringBuilder s = new StringBuilder();
			for (UsbDevice d : new TreeMap<String, UsbDevice>(usb.getDeviceList()).values()) {
				device = d;
				s.append(String.format("%s %04x:%04x '%s' class", d.getDeviceName(), d.getVendorId(), d.getProductId(), d.getProductName()));
				for (int i = 0; i < d.getInterfaceCount(); i++) s.append(' ').append(d.getInterface(i).getInterfaceClass());
				s.append(" permission ").append(usb.hasPermission(d)).append(" open ").append(talk(usb.openDevice(d))).append("; ");
				registerReceiver(new android.content.BroadcastReceiver() { @Override public void onReceive(android.content.Context c, android.content.Intent i) {
					System.out.println("HT usb permission: " + i.getBooleanExtra("permission", false) + " for " + ((UsbDevice)i.getParcelableExtra("device")).getProductName());
				} }, new android.content.IntentFilter("hwtest.USB"));
				usb.requestPermission(d, android.app.PendingIntent.getBroadcast(this, 0, new android.content.Intent("hwtest.USB"), 0));
			}
			return s;
		});
		t("audio devices", () -> { String s = ""; for (AudioDeviceInfo d : am.getDevices(AudioManager.GET_DEVICES_ALL)) s += d.getType() + (d.isSink() ? " out " : " in ") + Arrays.toString(d.getEncodings()); return s; });
		t("volume", () -> { String s = am.getStreamVolume(3) + "/" + am.getStreamMaxVolume(3); am.setStreamVolume(3, 40, 0); s += " set 40: " + am.getStreamVolume(3); am.setStreamVolume(3, 100, 0); return s; });
		t("rate", () -> am.getProperty(AudioManager.PROPERTY_OUTPUT_SAMPLE_RATE));
		t("audio callback", () -> { am.registerAudioDeviceCallback(new AudioDeviceCallback() { @Override public void onAudioDevicesAdded(AudioDeviceInfo[] a) { System.out.println("HT audio callback: added " + a.length); } }, null); return "registered"; });
		t("microphone", () -> { AudioRecord r = new AudioRecord(1, 16000, 16, 2, 4096); short[] p = new short[160]; r.startRecording(); String s = "state " + r.getState() + " recording " + r.getRecordingState() + " read " + r.read(p, 0, 160) + " " + r.read(new byte[320], 0, 320); r.stop(); r.release(); return s; });
		t("sensors", () -> sm.getDefaultSensor(Sensor.TYPE_ACCELEROMETER) + " " + sm.getSensorList(Sensor.TYPE_GYROSCOPE).size());
		t("features", () -> { String s = ""; for (FeatureInfo f : getPackageManager().getSystemAvailableFeatures()) s += (f.name == null ? "GLES " + f.getGlEsVersion() : f.name) + " "; return s; });
		t("nested scroll", () -> { FrameLayout f = new FrameLayout(this); f.onNestedScrollAccepted(f, f, 2); f.onNestedPreScroll(f, 0, 1, new int[2]); f.onNestedScroll(f, 0, 1, 0, 1); f.onStopNestedScroll(f); return "ok"; });
		t("dialog panel", () -> { Dialog d = new Dialog(this); return d.onPreparePanel(0, null, null) + " " + d.onMenuItemSelected(0, null) + " " + d.onCreatePanelView(0); });
		t("password", () -> { PasswordTransformationMethod.getInstance().afterTextChanged(null); return "ok"; });
		t("inset", () -> { Drawable d = new InsetDrawable(new ColorDrawable(Color.RED), 4); return d.getConstantState() == null ? "no state" : d.getConstantState().newDrawable().getClass().getSimpleName(); });
		t("submenu", () -> { SubMenu m = new PopupMenu(this, root).getMenu().addSubMenu("s"); m.clearHeader(); return m.setIcon(null) == m; });
		final android.net.ConnectivityManager cm = (android.net.ConnectivityManager)getSystemService(CONNECTIVITY_SERVICE);
		final android.net.wifi.WifiManager wm = (android.net.wifi.WifiManager)getSystemService(WIFI_SERVICE);
		final Call net = () -> {
			android.net.NetworkInfo i = cm.getActiveNetworkInfo();
			android.net.NetworkCapabilities c = cm.getNetworkCapabilities(cm.getActiveNetwork());
			return i.getTypeName() + " " + i.isConnected() + ", type " + i.getType() + ", cable " + (c != null && c.hasTransport(3)) + ", wifi " + (c != null && c.hasTransport(1)) + ", wifi on " + wm.isWifiEnabled() + ", network " + cm.getActiveNetwork();
		};
		t("network", net);
		t("network callback", () -> { cm.registerDefaultNetworkCallback(new android.net.ConnectivityManager.NetworkCallback() {
			@Override public void onAvailable(android.net.Network x) { System.out.println("HT network callback: available"); t("network", net); }
			@Override public void onLost(android.net.Network x) { System.out.println("HT network callback: lost"); t("network", net); }
		}); return "registered"; });
		registerReceiver(new android.content.BroadcastReceiver() {
			@Override public void onReceive(Context c, android.content.Intent i) { System.out.println("HT network broadcast: none " + i.getBooleanExtra("noConnectivity", false) + " type " + i.getIntExtra("networkType", -1)); }
		}, new android.content.IntentFilter("android.net.conn.CONNECTIVITY_CHANGE"));
		t("display mode", () -> { Display.Mode m = getWindowManager().getDefaultDisplay().getMode(); return m.getPhysicalWidth() + "x" + m.getPhysicalHeight(); });
		t("system certificates", () -> {
			java.security.KeyStore ks = java.security.KeyStore.getInstance("AndroidCAStore");
			ks.load(null, null);
			int system = 0, same = 0;
			for (String s : Collections.list(ks.aliases())) { if (s.matches("system:[0-9a-f]{8}\\.\\d")) system++; if (s.equals(ks.getCertificateAlias(ks.getCertificate(s)))) same++; }
			javax.net.ssl.TrustManagerFactory f = javax.net.ssl.TrustManagerFactory.getInstance(javax.net.ssl.TrustManagerFactory.getDefaultAlgorithm());
			f.init(ks);
			int trusted = ((javax.net.ssl.X509TrustManager)f.getTrustManagers()[0]).getAcceptedIssuers().length;
			return (ks.size() > 50) + ", all named " + (system == ks.size()) + ", found again " + (same == ks.size()) + ", trust manager has all " + (trusted == ks.size() && trusted > 0);
		});
		t("recorder", () -> { new MediaRecorder().prepare(); return "prepared"; });
		t("camera", () -> Camera.getNumberOfCameras() + " " + Camera.open(0));
		final Call awake = () -> new Scanner(new java.io.File(System.getenv("ATL_AWAKE"))).next();
		t("screen on, flag", () -> { getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON); return awake.run(); });
		t("screen on, flag and wake lock", () -> { PowerManager.WakeLock l = ((PowerManager)getSystemService(POWER_SERVICE)).newWakeLock(PowerManager.FULL_WAKE_LOCK, "t"); l.acquire(); getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON); String s = awake.run() + " then "; l.release(); return s + awake.run(); });
		t("screen on, partial lock", () -> { ((PowerManager)getSystemService(POWER_SERVICE)).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "t").acquire(); return awake.run(); });
		root.setKeepScreenOn(true);
		root.post(() -> { t("screen on, view", awake); root.setKeepScreenOn(false); t("screen on, view off", awake); });
		final int[] n = {0};
		final TimeAnimator a = new TimeAnimator();
		a.setTimeListener((an, total, delta) -> n[0]++);
		t("time animator", () -> { a.start(); return a.isRunning(); });
		new Handler().postDelayed(() -> {
			t("time animator after 1 s", () -> (n[0] > 5 ? "ticks" : n[0] + " ticks") + ", running " + a.isRunning());
			a.end();
			final int at = n[0];
			new Handler().postDelayed(() -> { t("time animator ended", () -> a.isRunning() + " " + (n[0] == at)); System.out.println("HT END"); }, 500);
		}, 1000);
	}
}
