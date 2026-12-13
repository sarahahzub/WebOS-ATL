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
	char panel[16], edid[96];
};

extern struct avd_caps caps;

/* probe the platform (files, the NDL library's symbols, the TV's config through luna) */
void caps_probe(void);
/* write the JSON for ATL to ATLVDEC_CAPS (no-op when unset); called again when the Starfish probe has run */
void caps_write(const char *backend);
