# DRM provider cut-out

`atl_drm_provider.h` is the stable C ABI that an optional external DRM provider implements.
The ATL runtime patch set (`runtime-build/patchset/atl/1930-drm-provider-cutout.patch`)
has the same header under `src/api-impl-jni/drm/` for its JNI loader
(`atl_drm_native.c`).

- WebOS-ATL keeps Android `MediaDrm`/`MediaCrypto`/`MediaCodec` semantics, built-in ClearKey,
  the L3 compatibility stub, provider loading and decoder integration.
- A provider is a shared library loaded with `dlopen(RTLD_LOCAL)` inside the app process. It
  declares capabilities via `probe_fn` and implements sessions, key requests/responses and
  sample decrypt (`atl_drm_provider.h`). Returned buffers are freed by `free_bytes_fn`.
- A secure-pipeline provider is accepted only when `atlvdec` also advertises that DRM type and
  `svpVersion` in `hwcaps.json` (`drm.securePipeline`/`drm.types`/`drm.svpVersion`). Audio may be
  decrypted clear; encrypted video must use `ATL_DRM_OUTPUT_SECURE_PIPELINE` and otherwise fails
  closed instead of handing decrypted video to the app.
- `native/atlvdec/proto.h` `avd_open` is extended (116 bytes, protocol-3 fields) with an optional
  `drm_flags`/`drm_type`/`svp_version` descriptor. Old protocol-2 helpers ignore the extra
  `AVD_OPEN` bytes; old ATL sends the old 56-byte struct, which new helpers zero-fill.

## Plugin bundle

Place a provider under the manager's writable `run/drm/<name>/`:

```
run/drm/example/
  manifest.json    {"name":"example","arch":"arm","abi":1,
                    "entry":"provider.so","probe":"provider-probe","priority":10}
  provider.so      implements atl_drm_provider_get(ATL_DRM_ABI_VERSION)
  provider-probe   executable: probe <entry.so>; exit 0 = usable on this TV
```

`manager/build/manager/drm_plugins.py` runs each probe in an isolated child with a timeout,
then writes `run/drm/active.conf` (`ENV_ATL_DRM_PROVIDER=...`). App launchers read it, export
`ATL_DRM_PROVIDER`, and pass a per-app `ATL_DRM_STORAGE_DIR` (`<app>/run/private/data/drm`).
No `/tmp` symlink farms or app-specific env are needed; missing/failed providers fall back to
ClearKey + L3 stub.
