package android.os;

/* Host fixture: no looper, so MediaDrm dispatches events directly. */
public final class Looper {
	private Looper() {}
	public static Looper myLooper() { return null; }
	public static Looper getMainLooper() { return null; }
}
