package android.media;

import java.nio.ByteBuffer;

/* Host fixture for the parts of MediaCodec that AtlMediaCodecCrypto uses. */
public class MediaCodec {
	public static final int BUFFER_FLAG_END_OF_STREAM = 0x4;
	public static final int CRYPTO_MODE_UNENCRYPTED = 0;
	public static final int CRYPTO_MODE_AES_CTR = 1;
	public static final int CRYPTO_MODE_AES_CBC = 2;

	private final String name;
	private final ByteBuffer input;
	private String mime = "video/avc";
	public byte[] queued;
	public int queuedOffset;
	public long queuedPresentationTimeUs;
	public int queuedFlags;
	public int queueCalls;

	public MediaCodec(String name) {
		this(name, 1 << 20);
	}

	public MediaCodec(String name, int capacity) {
		this.name = name;
		this.input = ByteBuffer.allocate(capacity);
	}

	public String getName() {
		return name;
	}

	public ByteBuffer getInputBuffer(int index) {
		return input;
	}

	String configuredMime() {
		return mime;
	}

	public void setConfiguredMime(String mime) {
		this.mime = mime;
	}

	public void queueInputBuffer(int index, int offset, int size, long presentationTimeUs, int flags) {
		queuedOffset = offset;
		queuedPresentationTimeUs = presentationTimeUs;
		queuedFlags = flags;
		queued = new byte[size];
		int old = input.position();
		input.position(offset);
		input.get(queued, 0, size);
		input.position(old);
		queueCalls++;
	}

	public static final class CryptoInfo {
		public int numSubSamples;
		public int[] numBytesOfClearData;
		public int[] numBytesOfEncryptedData;
		public byte[] key;
		public byte[] iv;
		public int mode;
		private Pattern pattern = new Pattern(0, 0);

		public void set(int newNumSubSamples, int[] newNumBytesOfClearData, int[] newNumBytesOfEncryptedData,
		                byte[] newKey, byte[] newIV, int newMode) {
			numSubSamples = newNumSubSamples;
			numBytesOfClearData = newNumBytesOfClearData;
			numBytesOfEncryptedData = newNumBytesOfEncryptedData;
			key = newKey;
			iv = newIV;
			mode = newMode;
			pattern = new Pattern(0, 0);
		}

		public void setPattern(Pattern newPattern) {
			pattern = newPattern != null ? newPattern : new Pattern(0, 0);
		}

		public Pattern getPattern() {
			return new Pattern(pattern.getEncryptBlocks(), pattern.getSkipBlocks());
		}

		int size() {
			int n = 0;
			for (int i = 0; i < numSubSamples; i++)
				n += (numBytesOfClearData != null ? numBytesOfClearData[i] : 0)
				     + (numBytesOfEncryptedData != null ? numBytesOfEncryptedData[i] : 0);
			return n;
		}

		public static final class Pattern {
			private int blocksToEncrypt;
			private int blocksToSkip;

			public Pattern(int blocksToEncrypt, int blocksToSkip) {
				this.blocksToEncrypt = blocksToEncrypt;
				this.blocksToSkip = blocksToSkip;
			}

			public void set(int blocksToEncrypt, int blocksToSkip) {
				this.blocksToEncrypt = blocksToEncrypt;
				this.blocksToSkip = blocksToSkip;
			}

			public int getEncryptBlocks() {
				return blocksToEncrypt;
			}

			public int getSkipBlocks() {
				return blocksToSkip;
			}
		}
	}

	public static final class CryptoException extends RuntimeException {
		public static final int ERROR_NO_KEY = 1;
		public static final int ERROR_KEY_EXPIRED = 2;
		public static final int ERROR_RESOURCE_BUSY = 3;
		public static final int ERROR_INSUFFICIENT_OUTPUT_PROTECTION = 4;
		public static final int ERROR_SESSION_NOT_OPENED = 5;
		public static final int ERROR_UNSUPPORTED_OPERATION = 6;
		public static final int ERROR_INSUFFICIENT_SECURITY = 7;
		public static final int ERROR_FRAME_TOO_LARGE = 8;
		public static final int ERROR_LOST_STATE = 9;
		private final int errorCode;

		public CryptoException(int errorCode, String detailMessage) {
			super(detailMessage);
			this.errorCode = errorCode;
		}

		public int getErrorCode() {
			return errorCode;
		}
	}
}
