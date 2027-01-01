package android.media;

/* Host fixture: tests toggle whether atlvdec advertised the secure DRM pipeline. */
public final class AtlHwCaps {
	public static boolean supported;
	public static String advertisedType = "WIDEVINE_MODULAR";
	public static int advertisedSvp = 30;

	private AtlHwCaps() {}

	public static boolean supportsDrm(String drmType, int svpVersion) {
		return supported && advertisedType.equals(drmType) && advertisedSvp == svpVersion;
	}
}
