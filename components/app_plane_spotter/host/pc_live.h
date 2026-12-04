// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "app_plane_spotter.h"

/* Start the PC live feed worker (see pc_live.c); loc is the fixed observer.
 * Returns the hooks for app_plane_spotter_config_t.platform, or NULL. */
const ps_platform_t *pc_live_start(const ps_location_t *loc);

/* Stop the worker; call after the controller is destroyed. */
void pc_live_stop(void);
