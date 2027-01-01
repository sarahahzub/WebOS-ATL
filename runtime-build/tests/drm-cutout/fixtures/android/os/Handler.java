package android.os;

/* Host fixture: the lifecycle test uses the direct (no-looper) path. */
public class Handler {
	public Handler() {}
	public Handler(Looper looper) {}
	public boolean post(Runnable r) {
		r.run();
		return true;
	}
}
