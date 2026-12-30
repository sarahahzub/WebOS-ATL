package android.media;

import android.media.MediaCrypto;
import android.media.MediaDrm;
import android.media.MediaDrmException;
import java.nio.charset.StandardCharsets;

public final class DrmOwnershipTest {
	private static int checks, failures;

	private static void check(boolean ok, String label) {
		checks++;
		if (!ok) {
			failures++;
			System.out.println("FAIL " + label);
		}
	}

	private interface Call {
		void run() throws Exception;
	}

	private static void rejected(Call call, String label) {
		try {
			call.run();
			check(false, label);
		} catch (MediaDrmException e) {
			check(true, label);
		} catch (Exception e) {
			throw new RuntimeException(e);
		}
	}

	public static void main(String[] args) throws Exception {
		byte[] response = "{\"keys\":[{\"kty\":\"oct\",\"k\":\"AAAAAAAAAAAAAAAAAAAAAA\",\"kid\":\"AQEBAQEBAQEBAQEBAQEBAQ\"}]}"
				.getBytes(StandardCharsets.UTF_8);
		MediaDrm a = new MediaDrm(MediaDrm.CLEARKEY_UUID);
		MediaDrm b = new MediaDrm(MediaDrm.CLEARKEY_UUID);
		byte[] sa = a.openSession();
		byte[] sb = b.openSession();
		a.provideKeyResponse(sa, response);
		b.provideKeyResponse(sb, response);

		check(a.queryKeyStatus(sa).size() == 1, "own session has its keys");
		check(b.queryKeyStatus(sa).isEmpty(), "foreign session status hidden");
		rejected(new Call() { public void run() throws Exception { b.getKeyRequest(sa, null, "video/mp4", 1, null); } },
		         "foreign key request rejected");
		rejected(new Call() { public void run() throws Exception { b.provideKeyResponse(sa, response); } },
		         "foreign key response rejected");
		b.removeKeys(sa);
		check(a.queryKeyStatus(sa).size() == 1, "foreign removeKeys ignored");
		b.closeSession(sa);
		check(a.queryKeyStatus(sa).size() == 1 && b.getOpenSessionCount() == 1, "foreign close ignored");

		a.closeSession(sa);
		check(a.getOpenSessionCount() == 0 && a.queryKeyStatus(sa).isEmpty(), "own close releases session");
		rejected(new Call() { public void run() throws Exception { a.provideKeyResponse(sa, response); } },
		         "closed session cannot be resurrected");
		a.closeSession(sa);
		check(a.getOpenSessionCount() == 0, "double close ignored");

		b.release();
		check(b.getOpenSessionCount() == 0 && b.queryKeyStatus(sb).isEmpty(), "release closes owned sessions");
		rejected(new Call() { public void run() throws Exception { b.provideKeyResponse(sb, response); } },
		         "released session rejected");
		rejected(new Call() { public void run() throws Exception { b.openSession(); } },
		         "released MediaDrm cannot open a session");

		/* mutating the caller's returned session id must not corrupt stored ownership */
		MediaDrm x = new MediaDrm(MediaDrm.CLEARKEY_UUID);
		byte[] first = x.openSession();
		byte[] second = x.openSession();
		byte[] preserved = second.clone();
		second[0] ^= 1;
		x.closeSession(preserved);
		x.closeSession(preserved);
		check(x.getOpenSessionCount() == 1, "close by value handles a cloned/mutated id");
		x.release();
		rejected(new Call() { public void run() throws Exception { x.provideKeyResponse(preserved, response); } },
		         "released original session rejected");
		check(first != null, "first session existed");

		System.out.println("checks=" + checks + " failures=" + failures);
		if (failures != 0)
			System.exit(1);
	}
}
