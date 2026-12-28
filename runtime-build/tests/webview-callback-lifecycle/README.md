# WebView helper-disconnect callback lifecycle

The host fixture extracts the exact CbeEngine evaluation, transport-send, reader-disconnect, reply-callback, ownership-claim and load code from the fully patched ATL source. It uses a queued callback dispatcher and an instrumented OutputStream to avoid a TV, network, or browser dependency. The fixture does not test the actual browser or protected playback.

From the WebOS-ATL checkout, after applying the ATL patchset:

```sh
python3 runtime-build/tests/webview-callback-lifecycle/run.py /path/to/atl/src/api-impl/android/webkit/CbeEngine.java /tmp/webview-callback-test
```

Requires Python 3 and Java. On the old source, the test reproduces retained callbacks, missing null results after EOF/write/flush failure, and a disconnect racing registration or the first ownership claim. On the fixed source, it verifies the ordinary successful-result path, duplicate/late reply suppression, renderer-loss notification, release of pending evaluations, no writes after close, and unchanged non-owner/fire-and-forget behavior. A null result on disconnection is an error completion, not a successful evaluation.