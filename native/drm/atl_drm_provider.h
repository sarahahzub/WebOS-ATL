/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * atl_drm_provider.h: the stable C ABI between WebOS-ATL and an external DRM provider.
 * The provider is a shared library loaded with dlopen(RTLD_LOCAL) inside the
 * ATL app process. It owns the platform CDM/session/licence implementation; ATL owns
 * Android MediaDrm/MediaCrypto/MediaCodec semantics, fallback and decoder integration.
 *
 * Rules:
 *  - Pure C ABI, no exceptions across the boundary, caller-owned fixed-size error buffers.
 *  - Structs start with struct_size and abi_version; unknown trailing fields are zero.
 *  - Returned byte buffers are allocated by the provider and released with free_bytes_fn.
 *  - probe_fn must be side-effect free beyond loading platform libraries and must not
 *    start threads or persistent work; ATL may call it in an isolated probe process.
 *  - All functions may be called from multiple threads; the provider serializes as needed.
 */
#ifndef ATL_DRM_PROVIDER_H
#define ATL_DRM_PROVIDER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ATL_DRM_ABI_VERSION 1u
#define ATL_DRM_UUID_STR_MAX 40
#define ATL_DRM_DRM_TYPE_MAX 48

/* Error codes (functions also return a negative status where noted). */
enum {
	ATL_DRM_OK = 0,
	ATL_DRM_ERR_UNSUPPORTED = -1,
	ATL_DRM_ERR_ABI = -2,
	ATL_DRM_ERR_INVALID = -3,
	ATL_DRM_ERR_NO_KEY = -4,
	ATL_DRM_ERR_DECRYPT = -5,
	ATL_DRM_ERR_INTERNAL = -6,
};

/* atl_drm_decrypt_result.output_mode */
enum {
	ATL_DRM_OUTPUT_CLEAR = 0,            /* decrypted audio sample ready for a normal decoder */
	ATL_DRM_OUTPUT_SECURE_PIPELINE = 1,  /* sample + SVP metadata for the TV secure pipeline */
};

/* atl_drm_sample.mode (matches MediaCodec.CryptoInfo.mode) */
enum {
	ATL_DRM_CRYPTO_UNENCRYPTED = 0,
	ATL_DRM_CRYPTO_AES_CTR = 1,
	ATL_DRM_CRYPTO_AES_CBC = 2,
};

/* atl_drm_caps.flags */
enum {
	ATL_DRM_CAP_SECURE_PIPELINE = 1u << 0, /* required for video: decrypt() returns ATL_DRM_OUTPUT_SECURE_PIPELINE */
	ATL_DRM_CAP_CBCS = 1u << 1,            /* cbcs / pattern encryption supported */
};

typedef struct atl_drm_caps {
	uint32_t struct_size;
	uint32_t abi_version;
	char provider[64];
	char uuid[ATL_DRM_UUID_STR_MAX];       /* canonical lowercase UUID string */
	int32_t max_security_level;            /* MediaDrm.SECURITY_LEVEL_* */
	char security_level[8];                /* e.g. "L1" / "L3" */
	char vendor[64];
	char version[32];
	char description[128];
	char algorithms[64];
	char system_id[64];
	uint8_t device_unique_id[64];
	uint32_t device_unique_id_len;
	char drm_type[ATL_DRM_DRM_TYPE_MAX];   /* e.g. "WIDEVINE_MODULAR"; "" if clear output only */
	int32_t svp_version;                   /* e.g. 30 on webOS 4 Widevine v8 */
	uint32_t flags;
	uint32_t priority;                     /* optional, higher wins among providers */
} atl_drm_caps;

typedef struct atl_drm_sample {
	uint32_t struct_size;
	uint32_t abi_version;
	int32_t video;                         /* 1 video, 0 audio */
	int32_t mode;                          /* ATL_DRM_CRYPTO_* */
	const uint8_t *sid;                    /* Android MediaDrm session id */
	size_t sid_len;
	const char *codec_name;
	const char *mime_type;
	const uint8_t *data;
	size_t data_len;
	const uint8_t *key;
	size_t key_len;
	const uint8_t *iv;
	size_t iv_len;
	const int32_t *clear_bytes;            /* num_subsamples entries */
	const int32_t *enc_bytes;              /* num_subsamples entries */
	int32_t num_subsamples;
	uint32_t crypt_blocks;                 /* pattern encryption blocks */
	uint32_t skip_blocks;
	int64_t pts_us;
} atl_drm_sample;

typedef struct atl_drm_decrypt_result {
	uint32_t struct_size;
	uint32_t abi_version;
	uint8_t *data;                         /* provider-allocated, freed by free_bytes_fn */
	size_t data_len;
	uint32_t output_mode;                  /* ATL_DRM_OUTPUT_* */
	char drm_type[ATL_DRM_DRM_TYPE_MAX];
	int32_t svp_version;
} atl_drm_decrypt_result;

typedef void (*atl_drm_log_fn)(void *user, const char *msg);

/* Asynchronous session events, matching android.media.MediaDrm.EVENT_* values. Events may be
 * delivered on any provider thread; the provider guarantees the session id remains owned by
 * the callback only for the duration of the call. */
enum {
	ATL_DRM_EVENT_PROVISION_REQUIRED = 1,
	ATL_DRM_EVENT_KEY_REQUIRED = 2,
	ATL_DRM_EVENT_KEY_EXPIRED = 3,
	ATL_DRM_EVENT_VENDOR_DEFINED = 4,
	ATL_DRM_EVENT_SESSION_RECLAIMED = 5,
};
typedef void (*atl_drm_event_fn)(void *user, int32_t event, const uint8_t *sid, size_t sid_len);

/* KeyRequest request types (android.media.MediaDrm.KeyRequest.REQUEST_TYPE_*). */
enum {
	ATL_DRM_REQUEST_INITIAL = 0,
	ATL_DRM_REQUEST_RENEWAL = 1,
	ATL_DRM_REQUEST_RELEASE = 2,
	ATL_DRM_REQUEST_NONE = 3,
	ATL_DRM_REQUEST_UPDATE = 4,
};

typedef struct atl_drm_provider {
	uint32_t struct_size;
	uint32_t abi_version;
	const char *name;

	/* Fill caps for uuid. 0 = supported/ready, negative = unsupported/not ready. */
	int (*probe_fn)(const char *uuid, atl_drm_caps *caps);

	/* Create a provider instance bound to uuid. NULL on error (err filled). */
	void *(*create_fn)(const char *uuid, char *err, size_t errn);
	void (*destroy_fn)(void *instance);

	/* Android openSession() generates the session id; the provider records it. */
	int (*open_session_fn)(void *instance, const uint8_t *sid, size_t sid_len, char *err, size_t errn);
	void (*close_session_fn)(void *instance, const uint8_t *sid, size_t sid_len);

	/* Key request / response; out is provider-allocated. optional_params is a NULL-terminated
	 * array of "key=value" strings (or NULL). */
	int (*get_key_request_fn)(void *instance, const uint8_t *sid, size_t sid_len,
	                          const uint8_t *init, size_t init_len, const char *mime_type,
	                          int key_type, const char *const *optional_params,
	                          char *err, size_t errn, uint8_t **out, size_t *out_len);
	int (*provide_key_response_fn)(void *instance, const uint8_t *sid, size_t sid_len,
	                               const uint8_t *response, size_t response_len,
	                               char *err, size_t errn, uint8_t **out, size_t *out_len);

	/* Write "kidhex=STATUS;kidhex2=STATUS" into out ("" if none). */
	int (*query_key_status_fn)(void *instance, const uint8_t *sid, size_t sid_len,
	                           char *out, size_t out_n, char *err, size_t errn);
	int (*remove_keys_fn)(void *instance, const uint8_t *sid, size_t sid_len);

	/* Decrypt/process one sample. result->data is provider-allocated (free_bytes_fn). Audio may
	 * return ATL_DRM_OUTPUT_CLEAR; encrypted video must return ATL_DRM_OUTPUT_SECURE_PIPELINE and
	 * the provider must declare ATL_DRM_CAP_SECURE_PIPELINE, else ATL rejects the sample. */
	int (*decrypt_fn)(void *instance, const atl_drm_sample *sample,
	                  atl_drm_decrypt_result *result, char *err, size_t errn);

	void (*free_bytes_fn)(void *instance, void *ptr);
	void (*set_log_fn)(void *instance, atl_drm_log_fn fn, void *user);

	/* Optional trailing ABI-1 entry points (present when struct_size covers them).
	 * set_event_callback_fn registers a listener for asynchronous key-status/expiry/license
	 * renewal events; pass NULL to unregister. last_key_request_type_fn returns the
	 * ATL_DRM_REQUEST_* type of the most recent get_key_request_fn result for this session. */
	void (*set_event_callback_fn)(void *instance, atl_drm_event_fn fn, void *user);
	int (*last_key_request_type_fn)(void *instance, const uint8_t *sid, size_t sid_len);
} atl_drm_provider;

/* Size of the original ABI-1 provider struct without the trailing optional entry points. */
#define ATL_DRM_PROVIDER_V1_SIZE offsetof(atl_drm_provider, set_event_callback_fn)

/* Entry point exported by the provider shared library. Returns NULL if the requested ABI
 * is not supported. */
const atl_drm_provider *atl_drm_provider_get(uint32_t abi_version);

#ifdef __cplusplus
}
#endif

#endif /* ATL_DRM_PROVIDER_H */
