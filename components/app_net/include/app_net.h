// SPDX-License-Identifier: Apache-2.0
#pragma once

/* Wi-Fi station on the Vibe Mode network, Wi-Fi scan and a small HTTPS client
 * for Plane Spotter. Device only. Contracts: ../README.md. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_NET_OFF = 0,
    APP_NET_NO_CONFIG,      /**< No Wi-Fi saved in Vibe Mode. */
    APP_NET_CONNECTING,     /**< Joining (or rejoining after a drop). */
    APP_NET_CONNECTED,      /**< Associated and holding an IPv4 address. */
} app_net_state_t;

/** One access point seen by a scan. */
typedef struct {
    uint8_t bssid[6];
    int8_t rssi_dbm;
    uint8_t channel;
} app_net_ap_t;

/** Result of app_net_http(). */
typedef struct {
    int status;             /**< HTTP status; 0 when no reply arrived. */
    size_t len;             /**< Body bytes stored (NUL appended). */
    bool truncated;         /**< The body did not fit. */
    uint32_t retry_after_s; /**< Retry-After header in seconds; 0 = absent. */
} app_net_reply_t;

/** Start the station with the Vibe Mode credentials and keep it connected
 *  (reconnects with back-off, forever). Task context, once. user_agent is
 *  copied and sent with every request. ESP_ERR_NVS_NOT_FOUND = no Wi-Fi
 *  set up (state APP_NET_NO_CONFIG). */
esp_err_t app_net_start(const char *user_agent);

app_net_state_t app_net_state(void);

/** Wait until connected; false on timeout or without configuration. */
bool app_net_wait_connected(uint32_t timeout_ms);

/** BSSID of the access point we are joined to; false when not connected. */
bool app_net_bssid(uint8_t out[6]);

/** Blocking scan (about 2 s) while connected. Skips networks that opt out of
 *  positioning ("_nomap" SSIDs). Strongest first, at most max. */
esp_err_t app_net_scan(app_net_ap_t *out, size_t max, size_t *count);

/** HTTPS GET (post_json NULL) or POST of a JSON body. Stores up to cap-1 body
 *  bytes in buf plus a NUL. Verifies servers with the IDF CA bundle. Blocks
 *  up to timeout_ms; one request at a time (internal lock). Returns ESP_OK when
 *  any HTTP reply arrived (check reply->status). */
esp_err_t app_net_http(const char *url, const char *post_json, char *buf, size_t cap, uint32_t timeout_ms,
                       app_net_reply_t *reply);

#ifdef __cplusplus
}
#endif
