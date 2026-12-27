# Codec capability regression tests

Compile the three patched ATL media classes and AtlFormatKeySet.java, together with the host-only Range and AtlHwCaps fixtures and CodecFormatTest.java. Run CodecFormatTest with Java 8 or later. These fixtures deliberately model a software-decoder capability probe; they are not shipped with the runtime. On an actual target the independent app probe checks real reports for normal H.264, oversized dimensions, unrealistic frame rate, mismatched MIME, and unsupported secure playback. Secure playback is never advertised by the test or correction.
