// SPDX-License-Identifier: Apache-2.0
/* PC simulator adapter. Environment variables seed states for tests and store
 * images:
 *   PS_SIM_LAT / PS_SIM_LON   observer position (default: Sofia centre)
 *   PS_SIM_RANGE              initial range in NM (default 25)
 *   PS_SIM_LOC                none | wifi | ip | shared | cached (default wifi)
 *   PS_SIM_SEED               traffic scenario seed (default 0 = standard scenario)
 *   PS_SIM_MIN_ALT            "show above" setting in ft (default 0)
 *   PS_SIM_HIDE_GROUND        1 = hide aircraft on the ground
 *   PS_SIM_FEED               sim (default) | live: real adsb.lol / adsbdb data via
 *                             curl, with the locating screen (see pc_live.c)
 *   PS_SIM_MAP                north (default) | compass: map-up setting
 *   PS_SIM_HEADING            simulated compass heading in degrees, or "spin"
 *                             (turns 10 deg/s); unset = no compass
 *   PS_SIM_UNCAL              1 = compass not calibrated yet
 *   PS_SIM_ALERT              overhead alert in NM: 0, 2, 5 (default) or 10
 *   PS_SIM_VERSION            version text in Settings (store images: the release)
 * Settings changes are not persisted on the PC.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_plane_spotter.h"
#include "gsp_sim_bridge.h"
#include "pc_live.h"

/* The bridge ABI has no caller context; keep only the owned handle here. */
static struct {
    app_plane_spotter_handle_t controller;
    float heading_deg;
    bool spin;
    bool calibrated;
} backend;

static bool sim_take_heading(void *ctx, ps_heading_t *out)
{
    (void)ctx;
    if (backend.spin) {
        backend.heading_deg = backend.heading_deg >= 359.0f ? 0.0f : backend.heading_deg + 1.0f;
    }
    *out = (ps_heading_t) {.heading_deg = backend.heading_deg, .valid = true, .calibrated = backend.calibrated};
    return true;
}

static void sim_haptic(void *ctx, ps_haptic_t pattern)
{
    (void)ctx;
    fprintf(stderr, "plane_spotter_backend: vibrate (%s)\n", pattern == PS_HAPTIC_ALERT ? "alert" : "tick");
}

static float env_float(const char *name, float fallback)
{
    const char *v = getenv(name);
    return (v && *v) ? (float)atof(v) : fallback;
}

static ps_loc_source_t env_source(void)
{
    const char *v = getenv("PS_SIM_LOC");
    if (!v || !strcmp(v, "wifi")) {
        return PS_LOC_WIFI;
    }
    if (!strcmp(v, "ip")) {
        return PS_LOC_IP;
    }
    if (!strcmp(v, "shared")) {
        return PS_LOC_SHARED;
    }
    if (!strcmp(v, "cached")) {
        return PS_LOC_CACHED;
    }
    return PS_LOC_NONE;
}

esp_gsp_err_t gsp_bridge_app_init(esp_gsp_handle_t ui)
{
    const char *feed = getenv("PS_SIM_FEED");
    const bool live = feed && !strcmp(feed, "live");
    ps_loc_source_t source = env_source();
    const ps_location_t loc = {
        .lat_deg = env_float("PS_SIM_LAT", 42.6977f),
        .lon_deg = env_float("PS_SIM_LON", 23.3219f),
        .elev_m = 550.0f,
        .accuracy_m = source == PS_LOC_IP ? 8000.0f : 35.0f,
        .source = source == PS_LOC_NONE ? PS_LOC_SHARED : source,
    };
    const char *heading = getenv("PS_SIM_HEADING");
    backend.spin = heading && !strcmp(heading, "spin");
    backend.heading_deg = (heading && !backend.spin) ? (float)atof(heading) : 0.0f;
    backend.calibrated = env_float("PS_SIM_UNCAL", 0.0f) == 0.0f;
    static const ps_sensors_t sensors = {.take_heading = sim_take_heading, .haptic = sim_haptic};
    const char *map = getenv("PS_SIM_MAP");
    const app_plane_spotter_config_t config = {
        .settings = {
            .range_nm = env_float("PS_SIM_RANGE", 25.0f),
            .min_alt_ft = (uint16_t)env_float("PS_SIM_MIN_ALT", 0.0f),
            .labels = PS_LABELS_ALL,
            .hide_ground = env_float("PS_SIM_HIDE_GROUND", 0.0f) != 0.0f,
            .map_up = (map && !strcmp(map, "compass")) ? PS_MAP_COMPASS : PS_MAP_NORTH,
            .alert_nm = (uint8_t)env_float("PS_SIM_ALERT", 5.0f),
        },
        .sensors = heading ? &sensors : NULL,
        .demo_traffic = !live,
        .demo_seed = (uint32_t)env_float("PS_SIM_SEED", 0.0f),
        .version = getenv("PS_SIM_VERSION") ? getenv("PS_SIM_VERSION") : (live ? "sim live" : "sim"),
        .platform = live ? pc_live_start(&loc) : NULL,
    };
    esp_gsp_err_t err = app_plane_spotter_create(ui, &config, &backend.controller);
    if (err != ESP_GSP_OK || live) {
        return err;     /* live: the worker supplies the fix after the locating steps */
    }
    if (source != PS_LOC_NONE) {
        err = app_plane_spotter_set_location(backend.controller, &loc);
    }
    return err;
}

void gsp_bridge_app_deinit(esp_gsp_handle_t ui)
{
    (void)ui;
    fprintf(stderr, "plane_spotter_backend: range=%.0f NM aircraft=%u\n",
            (double)app_plane_spotter_range_nm(backend.controller),
            app_plane_spotter_aircraft_count(backend.controller));
    const esp_gsp_err_t err = app_plane_spotter_destroy(&backend.controller);
    if (err != ESP_GSP_OK) {
        fprintf(stderr, "plane_spotter_backend: cleanup failed (%d)\n", err);
    }
    pc_live_stop();
}
