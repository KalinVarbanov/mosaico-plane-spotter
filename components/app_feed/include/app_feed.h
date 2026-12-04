// SPDX-License-Identifier: Apache-2.0
#pragma once

/* Device data task for Plane Spotter: joins Wi-Fi (app_net), locates the
 * observer (app_locate), polls the traffic sources and adsbdb routes, and
 * hands everything to the UI controller through ps_platform_t hooks.
 * Device only. Contracts: ../README.md. */

#include "app_plane_spotter.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *user_agent;     /**< Sent to every service, e.g. "PlaneSpotter/1.0 (ESP-Mosaico)"; copied. */
} app_feed_config_t;

/** Start the data task (once, task context). On success *hooks points to
 *  static hooks for app_plane_spotter_config_t.platform. The task runs until
 *  reboot; failures are reported through the hooks' status, not here. */
esp_err_t app_feed_start(const app_feed_config_t *config, const ps_platform_t **hooks);

#ifdef __cplusplus
}
#endif
