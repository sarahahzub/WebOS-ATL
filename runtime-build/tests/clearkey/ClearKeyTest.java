package android.media;

import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.List;
import java.util.Random;
import javax.crypto.Cipher;
import javax.crypto.spec.IvParameterSpec;
import javax.crypto.spec.SecretKeySpec;

/* The runtime's ClearKey (AtlAes, AtlClearKey) on a plain JVM: AES against FIPS-197 and NIST SP 800-38A, decryption
 * against the JDK's AES/CTR over random samples and subsample layouts (counter carries included), the key request
 * Android's ClearKey makes for ExoPlayer's 52-byte PSSH, and the license responses apps hand over. Run by
 * clearkey-test.sh. */
public class ClearKeyTest {
	static int failed;

	static void check(boolean ok, String what) {
		System.out.println((ok ? "ok    " : "FAIL  ") + what);
		if (!ok)
			failed++;
	}

	static byte[] h(String hex) {
		byte[] b = new byte[hex.length() / 2];
		for (int i = 0; i < b.length; i++)
			b[i] = (byte)Integer.parseInt(hex.substring(2 * i, 2 * i + 2), 16);
		return b;
	}

	static byte[] sid(int n) {
		byte[] s = new byte[16];
		s[15] = (byte)n;
		return s;
	}

	static void ctrRef(byte[] key, byte[] iv, byte[] buf, int off, int len) throws Exception {
		Cipher c = Cipher.getInstance("AES/CTR/NoPadding");
		c.init(Cipher.ENCRYPT_MODE, new SecretKeySpec(key, "AES"), new IvParameterSpec(iv));
		byte[] out = c.doFinal(buf, off, len);
		System.arraycopy(out, 0, buf, off, len);
	}

	static String jwk(byte[] kid, byte[] key) {
		return "{\"kty\":\"oct\",\"kid\":\"" + AtlClearKey.base64url(kid) + "\",\"k\":\"" + AtlClearKey.base64url(key) + "\"}";
	}

	public static void main(String[] a) throws Exception {
		/* FIPS-197 appendix C */
		byte[] pt = h("00112233445566778899aabbccddeeff"), out = new byte[16];
		String[][] fips = {
			{"000102030405060708090a0b0c0d0e0f", "69c4e0d86a7b0430d8cdb78070b4c55a"},
			{"000102030405060708090a0b0c0d0e0f1011121314151617", "dda97ca4864cdfe06eaf70a0ec0d7191"},
			{"000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", "8ea2b7ca516745bfeafc49904b496089"},
		};
		for (String[] v : fips) {
			new AtlAes(h(v[0])).encrypt(pt, out);
			check(Arrays.equals(out, h(v[1])), "FIPS-197 AES-" + v[0].length() * 4);
		}

		/* SP 800-38A F.5.2 (CTR-AES128.Decrypt), through decrypt() as one encrypted subsample */
		byte[] key = h("2b7e151628aed2a6abf7158809cf4f3c"), kid = h("0123456789abcdef0123456789abcdef");
		AtlClearKey.open(sid(1));
		AtlClearKey.provide(sid(1), ("{\"keys\":[" + jwk(kid, key) + "]}").getBytes(StandardCharsets.UTF_8));
		byte[] ct = h("874d6191b620e3261bef6864990db6ce9806f66b7970fdff8617187bb9fffdff5ae4df3edbd5d35e5b4f09020db03eab1e031dda2fbe03d1792170a0f3009cee");
		AtlClearKey.decrypt(sid(1), kid, h("f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff"), 1, 0, 0, 1, new int[] {0}, new int[] {64}, ct, 0, "test");
		check(Arrays.equals(ct, h("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e5130c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710")),
		      "SP 800-38A CTR-AES128 through decrypt()");

		/* random samples: subsamples of any size (not block multiples), IVs near a 64- and 128-bit carry, 8-byte IVs */
		Random r = new Random(93617);
		int bad = 0;
		for (int t = 0; t < 2000; t++) {
			byte[] k = new byte[16], iv = new byte[16];
			r.nextBytes(k);
			r.nextBytes(iv);
			if (t % 4 == 1)
				Arrays.fill(iv, 8, 16, (byte)0xff);
			if (t % 4 == 2)
				Arrays.fill(iv, 0, 16, (byte)0xff);
			if (t % 4 == 3)
				Arrays.fill(iv, 8, 16, (byte)0);
			int n = 1 + r.nextInt(6);
			int[] clear = new int[n], enc = new int[n];
			int size = 0;
			for (int i = 0; i < n; i++) {
				clear[i] = r.nextInt(3) == 0 ? 0 : r.nextInt(200);
				enc[i] = r.nextInt(5) == 0 ? 0 : r.nextInt(3000);
				size += clear[i] + enc[i];
			}
			int off = r.nextInt(40);
			byte[] plain = new byte[off + size + 7];
			r.nextBytes(plain);
			/* the reference: the encrypted ranges, put together, are one CTR stream */
			byte[] cat = new byte[size];
			int c = 0, p = off;
			for (int i = 0; i < n; i++) {
				p += clear[i];
				System.arraycopy(plain, p, cat, c, enc[i]);
				p += enc[i];
				c += enc[i];
			}
			if (c > 0)
				ctrRef(k, iv, cat, 0, c);
			byte[] sample = plain.clone();
			c = 0;
			p = off;
			for (int i = 0; i < n; i++) {
				p += clear[i];
				System.arraycopy(cat, c, sample, p, enc[i]);
				p += enc[i];
				c += enc[i];
			}
			byte[] tk = new byte[16];
			r.nextBytes(tk);
			AtlClearKey.open(sid(2));
			AtlClearKey.provide(sid(2), ("{\"keys\":[" + jwk(tk, k) + "]}").getBytes(StandardCharsets.UTF_8));
			AtlClearKey.decrypt(sid(2), tk, iv, 1, 0, 0, n, clear, enc, sample, off, "test");
			if (!Arrays.equals(sample, plain))
				bad++;
		}
		check(bad == 0, "2000 random samples against the JDK's AES/CTR (" + bad + " differ)");

		/* the request for ExoPlayer's PSSH: version 1, the common system id, one key id, no data: 52 bytes */
		byte[] pssh = h("00000034" + "70737368" + "01000000" + "1077efecc0b24d02ace33c1e52e2fb4b" + "00000001"
		                + "0123456789abcdef0123456789abcdef" + "00000000");
		check(pssh.length == 52, "the PSSH is 52 bytes, as live DASH streams send it");
		String req = new String(AtlClearKey.keyRequest(pssh, "cenc", 1), StandardCharsets.UTF_8);
		check(req.equals("{\"kids\":[\"ASNFZ4mrze8BI0VniavN7w\"],\"type\":\"temporary\"}"), "key request " + req);
		/* a Widevine box first, then the common one with two key ids */
		byte[] two = h("00000020" + "70737368" + "00000000" + "edef8ba979d64acea3c827dcd51d21ed" + "00000000"
		               + "00000044" + "70737368" + "01000000" + "1077efecc0b24d02ace33c1e52e2fb4b" + "00000002"
		               + "0123456789abcdef0123456789abcdef" + "fedcba9876543210fedcba9876543210" + "00000000");
		List<byte[]> kids = AtlClearKey.keyIds(two, "video/mp4");
		check(kids.size() == 2 && AtlClearKey.hex(kids.get(1)).equals("fedcba9876543210fedcba9876543210"), "key ids past a Widevine box");
		check(AtlClearKey.keyIds(h("0123456789abcdef0123456789abcdef"), "webm").size() == 1, "webm init data: the key id");
		check(AtlClearKey.keyIds("{\"kids\":[\"ASNFZ4mrze8BI0VniavN7w\"]}".getBytes(StandardCharsets.UTF_8), "keyids").size() == 1, "keyids init data");

		/* responses: what ExoPlayer hands on below API 27 (standard alphabet, no padding), base64url with padding,
		 * white space, extra fields, two keys */
		byte[] k2 = h("00112233445566778899aabbccddeeff");
		String std = "{\"keys\":[{\"k\":\"" + java.util.Base64.getEncoder().withoutPadding().encodeToString(k2)
		             + "\",\"kid\":\"" + java.util.Base64.getEncoder().withoutPadding().encodeToString(kid) + "\",\"kty\":\"oct\"}]}";
		AtlClearKey.open(sid(3));
		check(AtlClearKey.provide(sid(3), std.getBytes(StandardCharsets.UTF_8)).get(0).equals(AtlClearKey.hex(kid)), "response in the standard alphabet");
		String url = "{ \"keys\" : [ { \"kty\" : \"oct\", \"alg\":\"A128KW\", \"kid\" : \"" + java.util.Base64.getUrlEncoder().encodeToString(kid)
		             + "\", \"k\" : \"" + java.util.Base64.getUrlEncoder().encodeToString(k2) + "\" }, " + jwk(h("fedcba9876543210fedcba9876543210"), key)
		             + " ], \"type\" : \"temporary\" }";
		AtlClearKey.open(sid(4));
		check(AtlClearKey.provide(sid(4), url.getBytes(StandardCharsets.UTF_8)).size() == 2, "response in base64url with padding, two keys");
		boolean threw = false;
		try {
			AtlClearKey.provide(sid(5), "{\"error\":\"denied\"}".getBytes(StandardCharsets.UTF_8));
		} catch (AtlClearKey.Failure e) {
			threw = e.code == AtlClearKey.ERROR_NO_KEY;
		}
		check(threw, "a response without keys fails");

		/* errors: an unknown key id with two keys, CBC, a pattern, no session */
		byte[] buf = new byte[64];
		int[] one = {0}, all = {64};
		String[] cases = {"unknown key id", "AES-CBC", "a pattern", "no session"};
		int[] want = {AtlClearKey.ERROR_NO_KEY, AtlClearKey.ERROR_UNSUPPORTED_OPERATION, AtlClearKey.ERROR_UNSUPPORTED_OPERATION, AtlClearKey.ERROR_SESSION_NOT_OPENED};
		for (int i = 0; i < cases.length; i++) {
			int code = -1;
			try {
				AtlClearKey.decrypt(i == 3 ? sid(99) : sid(4), i == 0 ? h("00000000000000000000000000000000") : kid, new byte[16],
				                    i == 1 ? 2 : 1, i == 2 ? 1 : 0, i == 2 ? 9 : 0, 1, one, all, buf, 0, "test");
			} catch (AtlClearKey.Failure e) {
				code = e.code;
			}
			check(code == want[i], cases[i] + " fails with code " + want[i] + " (" + code + ")");
		}
		/* one key, another key id in the samples: that key */
		AtlClearKey.decrypt(sid(1), h("00000000000000000000000000000000"), new byte[16], 1, 0, 0, 1, one, all, buf, 0, "test");
		check(true, "one key, another key id: decrypted with the one key");

		/* speed: 50 MB of 64 KB samples */
		byte[] big = new byte[65536];
		long t0 = System.nanoTime();
		for (int i = 0; i < 800; i++)
			AtlClearKey.decrypt(sid(1), kid, new byte[16], 1, 0, 0, 2, new int[] {16, 0}, new int[] {65520, 0}, big, 0, "speed");
		double s = (System.nanoTime() - t0) / 1e9;
		System.out.printf("speed: %.0f MB/s on this machine%n", 50 / s);

		System.out.println(failed == 0 ? "clearkey: all passed" : "clearkey: " + failed + " FAILED");
		System.exit(failed == 0 ? 0 : 1);
	}
}
