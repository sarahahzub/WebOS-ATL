package android.media;

import android.atl.drm.AtlDrmException;
import android.atl.drm.DrmBackend;
import android.atl.drm.DrmCapabilities;
import java.util.HashMap;
import java.util.UUID;

public final class DrmCutoutTest {
	private static int pass;

	private static void check(String name, boolean ok) {
		if (!ok)
			throw new AssertionError(name);
		pass++;
		System.out.println("PASS " + name);
	}

	private static final class FakeBackend implements DrmBackend {
		boolean decryptCalled;
		boolean decryptThrows;
		boolean allowsClearVideo;
		boolean securePipeline;
		byte[] output;
		int outputMode;

		public UUID uuid() { return MediaDrmStub.WIDEVINE_UUID; }
		public DrmCapabilities capabilities() { return new DrmCapabilities(); }
		public boolean allowsClearVideo() { return allowsClearVideo; }
		public void registerSession(byte[] sessionId, EventListener listener) {}
		public void unregisterSession(byte[] sessionId, EventListener listener) {}
		public int getKeyRequestType(byte[] sessionId) { return 0; }
		public void openSession(byte[] sessionId) {}
		public void closeSession(byte[] sessionId) {}
		public byte[] getKeyRequest(byte[] sessionId, byte[] init, String mimeType, int keyType,
		                            HashMap<String, String> optionalParameters) { return new byte[0]; }
		public byte[] provideKeyResponse(byte[] sessionId, byte[] response) { return new byte[0]; }
		public HashMap<String, String> queryKeyStatus(byte[] sessionId) { return new HashMap<>(); }
		public void removeKeys(byte[] sessionId) {}
		public Pipeline pipeline(boolean video, String mimeType) {
			return video && securePipeline ? new Pipeline(true, "WIDEVINE_MODULAR", 30) : Pipeline.CLEAR;
		}
		public DecryptResult decrypt(byte[] sessionId, Sample sample) throws AtlDrmException {
			decryptCalled = true;
			if (decryptThrows)
				throw new AtlDrmException(MediaCodec.CryptoException.ERROR_UNSUPPORTED_OPERATION, "no CDM");
			DecryptResult r = new DecryptResult();
			r.data = output;
			r.outputMode = outputMode;
			return r;
		}
		public void release() {}
	}

	/* Only the UUID constant is needed by FakeBackend. */
	private static final class MediaDrmStub {
		static final UUID WIDEVINE_UUID = UUID.fromString("edef8ba9-79d6-4ace-a3c8-27dcd51d21ed");
	}

	private static MediaCodec.CryptoInfo clearInfo(int size) {
		MediaCodec.CryptoInfo info = new MediaCodec.CryptoInfo();
		info.set(1, new int[] { size }, new int[] { 0 }, null, null, MediaCodec.CRYPTO_MODE_UNENCRYPTED);
		return info;
	}

	private static MediaCodec.CryptoInfo encryptedInfo(int size) {
		MediaCodec.CryptoInfo info = new MediaCodec.CryptoInfo();
		info.set(1, new int[] { 0 }, new int[] { size }, new byte[16], new byte[16], MediaCodec.CRYPTO_MODE_AES_CTR);
		return info;
	}

	private static void clearSamplePassesWithoutCrypto() {
		MediaCodec codec = new MediaCodec("c2.android.avc.decoder");
		byte[] sample = { 1, 2, 3, 4, 5, 6, 7, 8 };
		ByteBufferUtil.put(codec.getInputBuffer(0), 0, sample);
		MediaCodec.CryptoInfo info = clearInfo(sample.length);
		AtlMediaCodecCrypto.queueSecureInputBuffer(null, codec, 0, 0, info, 1234L, 0);
		check("clear sample without MediaCrypto reaches MediaCodec unchanged",
		      codec.queueCalls == 1 && codec.queued.length == sample.length
		      && java.util.Arrays.equals(codec.queued, sample) && codec.queuedPresentationTimeUs == 1234L);
	}

	private static void clearSamplePassesWithStubBackend() {
		MediaCodec codec = new MediaCodec("c2.android.aac.decoder");
		byte[] sample = { 9, 8, 7, 6 };
		ByteBufferUtil.put(codec.getInputBuffer(0), 2, sample);
		FakeBackend backend = new FakeBackend();
		MediaCrypto crypto = new MediaCrypto(backend, "Widevine", new byte[] { 1 });
		AtlMediaCodecCrypto.queueSecureInputBuffer(crypto, codec, 0, 2, clearInfo(sample.length), 77L, 0);
		check("clear sample bypasses a CDM backend that cannot decrypt",
		      codec.queueCalls == 1 && !backend.decryptCalled && java.util.Arrays.equals(codec.queued, sample));
	}

	private static void encryptedSampleStillNeedsCrypto() {
		MediaCodec codec = new MediaCodec("c2.android.avc.decoder");
		ByteBufferUtil.put(codec.getInputBuffer(0), 0, new byte[] { 1, 2, 3, 4 });
		boolean threw = false;
		try {
			AtlMediaCodecCrypto.queueSecureInputBuffer(null, codec, 0, 0, encryptedInfo(4), 0L, 0);
		} catch (MediaCodec.CryptoException e) {
			threw = e.getErrorCode() == MediaCodec.CryptoException.ERROR_SESSION_NOT_OPENED;
		}
		check("encrypted sample still requires MediaCrypto", threw && codec.queueCalls == 0);
	}

	private static void videoClearOutputRejectedBeforeDecrypt() {
		MediaCodecList.audioDecoder = false;
		MediaCodec codec = new MediaCodec("c2.android.avc.decoder");
		ByteBufferUtil.put(codec.getInputBuffer(0), 0, new byte[] { 1, 2, 3, 4 });
		FakeBackend backend = new FakeBackend();
		backend.output = new byte[] { 7, 8, 9 };
		backend.outputMode = DrmBackend.OUTPUT_CLEAR;
		MediaCrypto crypto = new MediaCrypto(backend, "Widevine", new byte[] { 1 });
		boolean threw = false;
		try {
			AtlMediaCodecCrypto.queueSecureInputBuffer(crypto, codec, 0, 0, encryptedInfo(4), 0L, 0);
		} catch (MediaCodec.CryptoException e) {
			threw = e.getErrorCode() == MediaCodec.CryptoException.ERROR_UNSUPPORTED_OPERATION;
		}
		check("clear-output provider video is rejected before decrypt",
		      threw && !backend.decryptCalled && codec.queueCalls == 0);
	}

	private static void secureVideoOutputAccepted() {
		MediaCodecList.audioDecoder = false;
		MediaCodec codec = new MediaCodec("c2.android.avc.decoder");
		ByteBufferUtil.put(codec.getInputBuffer(0), 0, new byte[] { 1, 2, 3, 4 });
		FakeBackend backend = new FakeBackend();
		backend.securePipeline = true;
		backend.output = new byte[] { 42, 43 };
		backend.outputMode = DrmBackend.OUTPUT_SECURE_PIPELINE;
		MediaCrypto crypto = new MediaCrypto(backend, "Widevine", new byte[] { 1 });
		AtlMediaCodecCrypto.queueSecureInputBuffer(crypto, codec, 0, 0, encryptedInfo(4), 0L, 0);
		check("secure-pipeline video output reaches MediaCodec",
		      backend.decryptCalled && codec.queueCalls == 1
		      && java.util.Arrays.equals(codec.queued, backend.output));
	}

	private static void secureVideoProviderReturningClearRejected() {
		MediaCodecList.audioDecoder = false;
		MediaCodec codec = new MediaCodec("c2.android.avc.decoder");
		ByteBufferUtil.put(codec.getInputBuffer(0), 0, new byte[] { 1, 2, 3, 4 });
		FakeBackend backend = new FakeBackend();
		backend.securePipeline = true;
		backend.output = new byte[] { 5, 6 };
		backend.outputMode = DrmBackend.OUTPUT_CLEAR;
		MediaCrypto crypto = new MediaCrypto(backend, "Widevine", new byte[] { 1 });
		boolean threw = false;
		try {
			AtlMediaCodecCrypto.queueSecureInputBuffer(crypto, codec, 0, 0, encryptedInfo(4), 0L, 0);
		} catch (MediaCodec.CryptoException e) {
			threw = e.getErrorCode() == MediaCodec.CryptoException.ERROR_UNSUPPORTED_OPERATION;
		}
		check("provider claiming secure pipeline but returning clear video is rejected",
		      threw && backend.decryptCalled && codec.queueCalls == 0);
	}

	private static void audioClearOutputStillAllowed() {
		MediaCodecList.audioDecoder = true;
		MediaCodec codec = new MediaCodec("c2.android.aac.decoder");
		codec.setConfiguredMime("audio/mp4a-latm");
		ByteBufferUtil.put(codec.getInputBuffer(0), 0, new byte[] { 1, 2, 3, 4 });
		FakeBackend backend = new FakeBackend();
		backend.output = new byte[] { 9, 8 };
		backend.outputMode = DrmBackend.OUTPUT_CLEAR;
		MediaCrypto crypto = new MediaCrypto(backend, "Widevine", new byte[] { 1 });
		AtlMediaCodecCrypto.queueSecureInputBuffer(crypto, codec, 0, 0, encryptedInfo(4), 0L, 0);
		check("audio clear output is still allowed",
		      backend.decryptCalled && codec.queueCalls == 1
		      && java.util.Arrays.equals(codec.queued, backend.output));
		MediaCodecList.audioDecoder = false;
	}

	private static void clearKeyLegacyVideoStillAllowed() {
		MediaCodecList.audioDecoder = false;
		MediaCodec codec = new MediaCodec("c2.android.avc.decoder");
		ByteBufferUtil.put(codec.getInputBuffer(0), 0, new byte[] { 1, 2, 3, 4 });
		FakeBackend backend = new FakeBackend();
		backend.allowsClearVideo = true;
		backend.output = new byte[] { 6, 7 };
		backend.outputMode = DrmBackend.OUTPUT_CLEAR;
		MediaCrypto crypto = new MediaCrypto(backend, "ClearKey", new byte[] { 1 });
		AtlMediaCodecCrypto.queueSecureInputBuffer(crypto, codec, 0, 0, encryptedInfo(4), 0L, 0);
		check("built-in ClearKey keeps its existing clear video path",
		      backend.decryptCalled && codec.queueCalls == 1
		      && java.util.Arrays.equals(codec.queued, backend.output));
	}

	private static final class ByteBufferUtil {
		static void put(java.nio.ByteBuffer b, int offset, byte[] data) {
			int old = b.position();
			b.position(offset);
			b.put(data);
			b.position(old);
		}
	}

	public static void main(String[] args) {
		clearSamplePassesWithoutCrypto();
		clearSamplePassesWithStubBackend();
		encryptedSampleStillNeedsCrypto();
		videoClearOutputRejectedBeforeDecrypt();
		secureVideoOutputAccepted();
		secureVideoProviderReturningClearRejected();
		audioClearOutputStillAllowed();
		clearKeyLegacyVideoStillAllowed();
		System.out.println("PASS=" + pass);
	}
}
