/* What this TV can decode, worked out once per helper start and written for ATL (caps.c). */
#pragma once
#include <stddef.h>
#include <stdint.h>

struct avd_caps {
	char fw[32];       /* webOS release, e.g. "10.3.2" ("" unknown) */
	int webos;         /* its major number (10 = webOS 25); 0 unknown */
	char machine[32];  /* /etc/prefs/properties/machineName (SoC family), "" unknown */
	int jail_ok;       /* 0: a k3lp/k5lp TV whose jail lacks /dev/rtkmem - LG's media pipeline crashes there */
	int ndl;           /* libNDL_directmedia API: 2, 1, 0 = none / not usable */
	int ndl_v2_ok;     /* NDL API v2 may be called (webOS 5+ and its entry points are there) */
	/* com.webos.service.config/getConfigs, -1 = not known */
	int tv_known, hdr10, dolby_vision, dts, atmos, uhd, ddr_mb;
	int osd_w;         /* width of the TV's menu layer: 1920 on 4K models, less on smaller ones; 0 unknown */
	char panel[16], edid[96];
};

extern struct avd_caps caps;

/* probe the platform (files, the NDL library's symbols, the TV's config through luna) */
void caps_probe(void);
/* webOS 3 has LG's player but nothing behind it, so its first video is a trial. START before the Load, then PASSED (it
 * played), FAILED (an error, or it did not load) or CLOSED (the app closed it before either). A trial that neither
 * passed nor was closed counts as failed at the next start: the TV or the helper hung. After two of them hardware video
 * stays off until the TV's firmware or this helper changes. Main thread only. */
enum { TRIAL_START, TRIAL_PASSED, TRIAL_FAILED, TRIAL_CLOSED };
void caps_trial(int step);
int caps_trial_runs(void);
int caps_player_ok(void);
/* write the JSON for ATL to ATLVDEC_CAPS (no-op when unset); called again when the Starfish probe has run */
void caps_write(const char *backend);
