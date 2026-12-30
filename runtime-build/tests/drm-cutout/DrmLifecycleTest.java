package android.atl.drm;

import android.media.MediaCrypto;
import android.media.MediaDrm;
import android.media.MediaDrmException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

public final class DrmLifecycleTest {
	private static int pass;

	private static void check(String name, boolean ok) {
		if (!ok)
			throw new AssertionError(name);
		pass++;
		System.out.println("PASS " + name);
	}

	private static final class Events implements MediaDrm.OnEventListener {
		final List<byte[]> sessions = new ArrayList<>();
		final List<Integer> types = new ArrayList<>();

		public void onEvent(MediaDrm md, byte[] sessionId, int event, int extra, byte[] data) {
			sessions.add(sessionId);
			types.add(event);
		}

		int count(byte[] sid) {
			int n = 0;
			for (byte[] s : sessions)
				if (Arrays.equals(s, sid))
					n++;
			return n;
		}
	}

	public static void main(String[] args) throws Exception {
		DrmCapabilities caps = new DrmCapabilities();
		caps.provider = "test";
		caps.securityLevel = "L1";
		caps.drmType = "WIDEVINE_MODULAR";
		caps.svpVersion = 30;
		caps.securePipeline = true;
		NativeDrm.nextCaps = caps;

		MediaDrm d1 = new MediaDrm(MediaDrm.WIDEVINE_UUID);
		MediaDrm d2 = new MediaDrm(MediaDrm.WIDEVINE_UUID);
		check("two MediaDrm instances share one provider", NativeDrm.created == 1 && NativeDrm.callbackSet);

		byte[] s1a = d1.openSession();
		byte[] s1b = d1.openSession();
		byte[] s2 = d2.openSession();
		Events e1 = new Events(), e2 = new Events();
		d1.setOnEventListener(e1);
		d2.setOnEventListener(e2);

		NativeDrm.fireEvent(s1a, MediaDrm.EVENT_KEY_REQUIRED);
		NativeDrm.fireEvent(s2, MediaDrm.EVENT_KEY_REQUIRED);
		NativeDrm.fireEvent(s1a, MediaDrm.EVENT_KEY_REQUIRED);
		NativeDrm.fireEvent(s1b, MediaDrm.EVENT_KEY_REQUIRED);
		check("events go to the MediaDrm that opened each session",
		      e1.count(s1a) == 2 && e1.count(s1b) == 1 && e1.count(s2) == 0 && e2.count(s2) == 1
		      && e2.count(s1a) == 0 && e2.types.get(0) == MediaDrm.EVENT_KEY_REQUIRED);

		/* closing with an equal copy still removes the session and stops its events */
		final byte[] s1aClone = s1a.clone();
		final byte[] s1aRef = s1a;
		d1.closeSession(s1aClone);
		NativeDrm.fireEvent(s1aRef, MediaDrm.EVENT_KEY_REQUIRED);
		check("closeSession matches session ids by value and stops its events",
		      e1.count(s1a) == 2 && e1.count(s1b) == 1 && NativeDrm.closedSessions == 1);

		d1.release();
		check("releasing one MediaDrm keeps the shared provider for the other",
		      NativeDrm.destroyed == 0 && NativeDrm.closedSessions == 2 && NativeDrm.callbackSet);
		NativeDrm.fireEvent(s2, MediaDrm.EVENT_KEY_REQUIRED);
		check("the remaining MediaDrm still receives its events after the other released",
		      e2.count(s2) == 2);

		d2.release();
		d2.release();
		check("last release detaches and destroys the provider once",
		      NativeDrm.destroyed == 1 && !NativeDrm.callbackSet && NativeDrm.closedSessions == 3);

		MediaDrm d3 = new MediaDrm(MediaDrm.WIDEVINE_UUID);
		byte[] s3 = d3.openSession();
		check("a new MediaDrm after teardown opens a fresh provider",
		      NativeDrm.created == 2 && s3 != null && NativeDrm.openedSessions == 4);
		d3.release();
		check("the fresh provider tears down too", NativeDrm.destroyed == 2);

		/* MediaCrypto keeps the backend alive while it can still be used by a codec. */
		MediaDrm d4 = new MediaDrm(MediaDrm.WIDEVINE_UUID);
		byte[] s4 = d4.openSession();
		MediaCrypto crypto = new MediaCrypto(MediaDrm.WIDEVINE_UUID, s4);
		d4.release();
		check("MediaDrm release does not destroy a backend still held by MediaCrypto",
		      NativeDrm.destroyed == 2);
		crypto.release();
		crypto.release();
		check("last MediaCrypto release destroys the provider",
		      NativeDrm.destroyed == 3 && !NativeDrm.callbackSet && NativeDrm.closedSessions == 5);

		boolean threw = false;
		try {
			d4.openSession();
		} catch (MediaDrmException e) {
			threw = true;
		}
		check("a released MediaDrm cannot open new sessions", threw);
		System.out.println("PASS=" + pass);
	}
}
