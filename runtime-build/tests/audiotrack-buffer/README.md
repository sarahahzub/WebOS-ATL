# AudioTrack ByteBuffer contract test
Run: python3 run.py /path/to/the/patched/src/api-impl/android/media/AudioTrack.java

The file must be the actual ATL source after the build's patchset, not a copied
method. The test extracts the real Java overload and replaces only the downstream
byte-array sink with a record of what would be written. It verifies malformed
parameters never reach a sink and confirms position, partial transfer and array
offset behavior. It needs no device and plays no audio.

Baseline reproduced five failures on the exact pinned ATL source 07c34aba after
0.2.260's 0920/1150 patches. The 1560 patch preserves valid write behavior and
returns ERROR_BAD_VALUE for malformed parameters as required by the Android
AudioTrack API. No native decoder/sink code changed.

Reference: https://developer.android.com/reference/android/media/AudioTrack

The follow-up 1570 patch rejects invalid explicit write modes in the byte[], short[], and float[] overloads before entry into the sink; run python3 run_array.py /path/to/patched/AudioTrack.java.
