package com.atl.backtest;

import android.os.Bundle;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;

/** backtest C: registers an Android 13 OnBackInvokedCallback (by reflection, so the app also runs where the API is
 * missing). The first Back must reach the callback, which then unregisters itself; the second Back finishes C. */
public class CActivity extends Base {
	Object dispatcher, callback;

	@Override
	protected void onCreate(Bundle b) {
		super.onCreate(b);
		try {
			dispatcher = getClass().getMethod("getOnBackInvokedDispatcher").invoke(this);
			final Class<?> cbClass = Class.forName("android.window.OnBackInvokedCallback");
			callback = Proxy.newProxyInstance(cbClass.getClassLoader(), new Class<?>[] { cbClass }, new InvocationHandler() {
				public Object invoke(Object p, Method m, Object[] a) throws Throwable {
					if (m.getName().equals("onBackInvoked")) {
						log("C onBackInvoked (callback), unregistering");
						dispatcher.getClass().getMethod("unregisterOnBackInvokedCallback", cbClass).invoke(dispatcher, callback);
					}
					return m.getName().equals("hashCode") ? System.identityHashCode(p) : m.getName().equals("equals") ? p == a[0] : null;
				}
			});
			Class<?> dc = Class.forName("android.window.OnBackInvokedDispatcher");
			dc.getMethod("registerOnBackInvokedCallback", int.class, cbClass).invoke(dispatcher, 0, callback);
			log("C back callback registered on " + dispatcher.getClass().getName());
		} catch (Throwable t) {
			log("C back callback not available: " + t);
		}
	}
}
