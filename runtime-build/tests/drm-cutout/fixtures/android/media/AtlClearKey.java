package android.media;

import java.util.HashMap;
import java.util.UUID;

/* Host fixture for the ClearKey calls used by AtlClearKeyBackend. */
final class AtlClearKey {
	static final class Failure extends Exception {
		final int code;
		Failure(int code, String message) {
			super(message);
			this.code = code;
		}
	}

	private AtlClearKey() {}

	private static final UUID CLEARKEY =
			UUID.fromString("e2719d58-a985-b3c9-781a-b030af78d30e");

	static boolean is(UUID uuid) {
		return CLEARKEY.equals(uuid);
	}

	static void open(byte[] sessionId) {}
	static void close(byte[] sessionId) {}
	static byte[] keyRequest(byte[] init, String mime, int keyType) { return new byte[0]; }
	static void provide(byte[] sessionId, byte[] response) throws Failure {}
	static HashMap<String, String> keyStatus(byte[] sessionId) { return new HashMap<>(); }
	static void removeKeys(byte[] sessionId) {}
	static void decrypt(byte[] sessionId, byte[] key, byte[] iv, int mode, int cryptBlocks, int skipBlocks,
	                    int nsubs, int[] clear, int[] enc, byte[] data, int offset, String codec)
			throws Failure {}
}
