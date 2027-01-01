package android.media;

import android.atl.drm.DrmBackend;

/* Host fixture for the backend/session accessors AtlMediaCodecCrypto uses. */
public final class MediaCrypto {
	private final DrmBackend backend;
	private final String scheme;
	private final byte[] session;

	public MediaCrypto(DrmBackend backend, String scheme, byte[] session) {
		this.backend = backend;
		this.scheme = scheme;
		this.session = session;
	}

	DrmBackend backend() {
		return backend;
	}

	String scheme() {
		return scheme;
	}

	byte[] session() {
		return session;
	}
}
