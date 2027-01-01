package android.atl.drm;

/* Host fixture for the JNI bridge used by NativeDrmBackend tests. */
final class NativeDrm {
	static DrmCapabilities nextCaps;
	static String probePath;
	static int created;
	static int destroyed;
	static int openedSessions;
	static int closedSessions;
	static byte[] lastClosedSession;
	static Object callback;
	static boolean callbackSet;

	private NativeDrm() {}

	static String nativeProbe(String path, String uuid) {
		probePath = path;
		return "caps";
	}

	static long nativeCreate(String path, String uuid) {
		return 100 + (++created);
	}

	static void nativeDestroy(long handle) {
		destroyed++;
	}

	static String nativeLastError(long handle) { return ""; }

	static void nativeSetEventCallback(long handle, Object cb) {
		callback = cb;
		callbackSet = cb != null;
	}

	static void fireEvent(byte[] sessionId, int event) {
		Object cb = callback;
		if (cb instanceof NativeDrmBackend)
			((NativeDrmBackend) cb).onNativeDrmEvent(sessionId, event);
	}

	static int nativeOpenSession(long handle, byte[] sid) {
		openedSessions++;
		return 0;
	}

	static void nativeCloseSession(long handle, byte[] sid) {
		closedSessions++;
		lastClosedSession = sid == null ? null : sid.clone();
	}

	static int nativeRemoveKeys(long handle, byte[] sid) { return 0; }
	static int nativeKeyRequestType(long handle, byte[] sid) { return 0; }
	static byte[] nativeGetKeyRequest(long handle, byte[] sid, byte[] init, String mime, int type, String[] params) { return new byte[0]; }
	static byte[] nativeProvideKeyResponse(long handle, byte[] sid, byte[] response) { return new byte[0]; }
	static String nativeQueryKeyStatus(long handle, byte[] sid) { return ""; }
	static byte[] nativeDecrypt(long handle, byte[] sid, boolean video, String codec, String mime,
	                            byte[] data, byte[] key, byte[] iv, int[] clear, int[] enc,
	                            int nsubs, int crypt, int skip, int mode, long pts, int[] meta) { return new byte[0]; }

	static DrmCapabilities parseCaps(String text) {
		return nextCaps;
	}
}
