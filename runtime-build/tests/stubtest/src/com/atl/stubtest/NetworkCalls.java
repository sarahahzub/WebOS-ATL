package com.atl.stubtest;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.os.IBinder;
import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.io.InputStream;
import java.net.InetAddress;
import java.net.Proxy;
import java.net.URL;
import java.net.URLConnection;

/** The active network's calls, and binding to a service that is not there. */
final class NetworkCalls implements Runnable {
	private final Context context;

	private NetworkCalls(Context context) {
		this.context = context;
	}

	/* Android allows no name lookups on the main thread */
	static void check(Context context) throws InterruptedException {
		Thread t = new Thread(new NetworkCalls(context), "NetworkCalls");
		t.start();
		t.join();
	}

	static final class Connection implements ServiceConnection {
		@Override public void onServiceConnected(ComponentName n, IBinder b) {}
		@Override public void onServiceDisconnected(ComponentName n) {}
	}

	private static String defaultRoute() throws Exception {
		try (BufferedReader r = new BufferedReader(new FileReader("/proc/net/route"))) {
			for (String line = r.readLine(); line != null; line = r.readLine()) {
				String[] f = line.trim().split("\\s+");
				if (f.length > 7 && f[1].equals("00000000") && f[7].equals("00000000"))
					return f[0];
			}
		}
		return null;
	}

	private static String read(URLConnection c) throws Exception {
		if (c == null)
			return null;
		byte[] b = new byte[16];
		try (InputStream in = c.getInputStream()) {
			return new String(b, 0, in.read(b), "UTF-8");
		}
	}

	@Override public void run() {
		try {
			ConnectivityManager cm = (ConnectivityManager)context.getSystemService(Context.CONNECTIVITY_SERVICE);
			Network n = cm.getActiveNetwork();
			InetAddress one = n.getByName("127.0.0.1");
			MainActivity.check("network-getByName", one != null && one.isLoopbackAddress(), one);
			InetAddress[] all = n.getAllByName("localhost");
			MainActivity.check("network-getAllByName", all != null && all.length > 0 && all[0].isLoopbackAddress(), all == null ? null : all.length);
			Network same = Network.fromNetworkHandle(n.getNetworkHandle());
			MainActivity.check("network-fromNetworkHandle", n.equals(same), same);
			File f = new File(context.getCacheDir(), "network");
			try (FileOutputStream out = new FileOutputStream(f)) {
				out.write("hello".getBytes("UTF-8"));
			}
			URL url = f.toURI().toURL();
			String text = read(n.openConnection(url));
			MainActivity.check("network-openConnection", "hello".equals(text), text);
			text = read(n.openConnection(url, Proxy.NO_PROXY));
			MainActivity.check("network-openConnection-proxy", "hello".equals(text), text);
			String route = defaultRoute();
			LinkProperties link = cm.getLinkProperties(n);
			MainActivity.check("link-interface", route == null ? link == null : link != null && route.equals(link.getInterfaceName()),
			                   route + " / " + (link == null ? null : link.getInterfaceName()));
			for (String[] s : new String[][] {
			         {"com.google.android.gms.ads.service.START", "com.google.android.gms"},
			         {"com.google.android.finsky.BIND_IN_APP_REVIEW_SERVICE", "com.android.vending"}}) {
				boolean bound = context.bindService(new Intent(s[0]).setPackage(s[1]), new Connection(), Context.BIND_AUTO_CREATE);
				MainActivity.check("bind-without-a-service", !bound, s[0]);
			}
			boolean bound = context.bindService(new Intent("com.google.android.gms.appset.service.START").setPackage("com.google.android.gms"),
			                                    new Connection(), Context.BIND_AUTO_CREATE);
			MainActivity.check("bind-with-a-service", bound, "appset");
		} catch (Throwable e) {
			MainActivity.check("network", false, e);
		}
	}
}
