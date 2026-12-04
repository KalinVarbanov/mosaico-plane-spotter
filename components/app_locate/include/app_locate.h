// SPDX-License-Identifier: Apache-2.0
#pragma once

/* Observer position for Plane Spotter: Shared information override, last fix
 * in NVS, Wi-Fi positioning with IP fallback (BeaconDB). Device only; the
 * caller (app_feed) orders the steps. Contracts: ../README.md. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_LOCATE_NONE = 0,
    APP_LOCATE_SHARED,      /**< home_lat / home_lon in Vibe Mode shared information. */
    APP_LOCATE_WIFI,        /**< BeaconDB from nearby access points. */
    APP_LOCATE_IP,          /**< BeaconDB IP fallback (city level). */
    APP_LOCATE_CACHED,      /**< Last good fix from NVS. */
} app_locate_source_t;

typedef struct {
    float lat_deg, lon_deg;
    float accuracy_m;       /**< 1-sigma metres; 0 = unknown. */
    app_locate_source_t source;
} app_locate_fix_t;

/** Steps reported by app_locate_online(), for the locating screen. */
typedef enum { APP_LOCATE_STEP_SCAN = 0, APP_LOCATE_STEP_POSITION, APP_LOCATE_STEP_IP } app_locate_step_t;
typedef enum { APP_LOCATE_ACTIVE = 0, APP_LOCATE_OK, APP_LOCATE_FAILED, APP_LOCATE_SKIPPED } app_locate_result_t;
typedef void (*app_locate_progress_cb_t)(app_locate_step_t step, app_locate_result_t result, const char *text,
                                         void *ctx);

/** home_lat / home_lon from shared information (decimal degrees, user typed). */
bool app_locate_shared(app_locate_fix_t *out);

/** Last saved fix and the BSSID of the network it was made on. */
bool app_locate_cached(app_locate_fix_t *out, uint8_t bssid[6]);

/** Save a Wi-Fi or IP fix with the current BSSID (app nvs partition). */
esp_err_t app_locate_save(const app_locate_fix_t *fix, const uint8_t bssid[6]);

/** Scan and ask BeaconDB (needs app_net connected). buf/cap is scratch for the
 *  request and reply (>= 4 KB). Blocks several seconds. progress may be NULL. */
esp_err_t app_locate_online(app_locate_fix_t *out, char *buf, size_t cap, app_locate_progress_cb_t progress,
                            void *ctx);

#ifdef __cplusplus
}
#endif
