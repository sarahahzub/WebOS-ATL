package android.atl.drm;

import android.media.AtlHwCaps;
import java.util.UUID;

public final class DrmSelectionTest {
	private static int pass;

	private static void check(String name, boolean ok) {
		if (!ok)
			throw new AssertionError(name);
		pass++;
		System.out.println("PASS " + name);
	}

	public static void main(String[] args) {
		UUID wv = UUID.fromString("edef8ba9-79d6-4ace-a3c8-27dcd51d21ed");
		DrmCapabilities caps = new DrmCapabilities();
		caps.provider = "test";
		caps.securityLevel = "L1";
		caps.drmType = "WIDEVINE_MODULAR";
		caps.svpVersion = 30;
		caps.securePipeline = true;
		NativeDrm.nextCaps = caps;
		AtlHwCaps.supported = false;
		NativeDrmBackend backend = NativeDrmBackend.open("/plugin.so", wv);
		check("secure provider is selected before hwcaps.json exists", backend != null);
		check("without hwcaps the pipeline is not advertised as secure",
		      backend != null && !backend.pipeline(true, "video/avc").securePipeline);
		AtlHwCaps.supported = true;
		DrmBackend.Pipeline p = backend.pipeline(true, "video/avc");
		check("once hwcaps appears the same backend reports the secure pipeline",
		      p.securePipeline && "WIDEVINE_MODULAR".equals(p.drmType) && p.svpVersion == 30);
		check("audio keeps the clear pipeline",
		      !backend.pipeline(false, "audio/mp4a-latm").securePipeline);
		AtlHwCaps.supported = false;
		check("a changed hwcaps is re-read, not cached as secure",
		      !backend.pipeline(true, "video/avc").securePipeline);
		backend.release();
		System.out.println("PASS=" + pass);
	}
}
