// SPDX-License-Identifier: Apache-2.0
#pragma once

/* Plane Spotter GSP UI controller (portable: no IDF/FreeRTOS/BSP).
 * Ownership, threading and lifecycle: ../README.md. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "app_traffic.h"
#include "esp_gsp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct app_plane_spotter *app_plane_spotter_handle_t;

/** Where the observer position came from (shown on the radar). */
typedef enum {
    PS_LOC_NONE = 0,        /**< Still locating. */
    PS_LOC_SHARED,          /**< home_lat/home_lon from Vibe Mode shared information. */
    PS_LOC_WIFI,            /**< Wi-Fi positioning (BeaconDB). */
    PS_LOC_IP,              /**< IP geolocation (city level). */
    PS_LOC_CACHED,          /**< Last good fix from NVS. */
} ps_loc_source_t;

/** Which aircraft get datablocks on the radar. */
typedef enum {
    PS_LABELS_ALL = 0,      /**< All (up to 40 aircraft; emergencies always). */
    PS_LABELS_SELECTED,     /**< Only the selected aircraft and emergencies. */
    PS_LABELS_OFF,          /**< Only emergencies. */
} ps_labels_t;

/** What the top of the radar points at. */
typedef enum {
    PS_MAP_NORTH = 0,       /**< North up. */
    PS_MAP_COMPASS,         /**< The direction the user faces (magnetometer). */
} ps_map_up_t;

/** User settings (Settings page, the range pill and the orient button). */
typedef struct {
    float range_nm;         /**< Snapped to the nearest step, 2..250 NM. */
    uint16_t min_alt_ft;    /**< Hide airborne traffic below this, 0..35000 ft in 1000 ft steps. */
    ps_labels_t labels;
    bool hide_ground;       /**< Hide aircraft on the ground. */
    ps_map_up_t map_up;
    uint8_t alert_nm;       /**< Overhead alert distance: 0 (off), 2, 5 or 10 NM. */
} app_plane_spotter_settings_t;

/** Called on the UI task after the user changed a setting (persist it here;
 *  keep it short, it runs on the render task). */
typedef void (*app_plane_spotter_settings_cb_t)(const app_plane_spotter_settings_t *settings, void *ctx);

/** Observer fix supplied by the platform (device locator or PC adapter). */
typedef struct {
    float lat_deg;
    float lon_deg;
    float elev_m;
    float accuracy_m;       /**< 1-sigma horizontal accuracy, metres; 0 = unknown. */
    ps_loc_source_t source;
} ps_location_t;

/** Data feed state shown in the radar's top-right corner. */
typedef enum {
    PS_FEED_SIM = 0,        /**< Built-in simulated traffic. */
    PS_FEED_CONNECTING,     /**< Joining Wi-Fi or waiting for the first batch. */
    PS_FEED_LIVE,           /**< Recent batch from adsb.lol / adsb.fi. */
    PS_FEED_NO_WIFI,        /**< No Wi-Fi set up in Vibe Mode. */
    PS_FEED_OFFLINE,        /**< Network or service errors; old data ages out. */
} ps_feed_state_t;

/** Steps of the locating screen, in display order. */
enum { PS_STEP_WIFI, PS_STEP_SCAN, PS_STEP_POSITION, PS_STEP_IP, PS_STEP_FEED, PS_STEP_COUNT };

typedef enum {
    PS_STEP_PENDING = 0,    /**< "…" */
    PS_STEP_ACTIVE,         /**< "…" (running) */
    PS_STEP_OK,             /**< "✓ text" */
    PS_STEP_FAILED,         /**< "✕ text" */
    PS_STEP_SKIPPED,        /**< "— text" */
} ps_step_state_t;

#define PS_STEP_TEXT_LEN 20

/** Platform status for the locating screen and the feed label. */
typedef struct {
    ps_feed_state_t feed;
    bool locating;          /**< Show the locating screen. */
    struct {
        ps_step_state_t state;
        char text[PS_STEP_TEXT_LEN];    /**< Short result, e.g. "±35 m"; UTF-8 within the scene charset. */
    } steps[PS_STEP_COUNT];
} ps_status_t;

/** Live data services, polled by the controller on the UI task from its frame
 *  timer (10 Hz). Every hook must return at once (copy under a short lock,
 *  never wait for the network). All hooks are optional; see ../README.md. */
typedef struct {
    /** Status changed since the last call? Then fill *out. */
    bool (*take_status)(void *ctx, ps_status_t *out);
    /** New observer fix since the last call? Then fill *out. */
    bool (*take_location)(void *ctx, ps_location_t *out);
    /** A batch newer than the last call: copy up to max reports into out and
     *  return their number (0 = empty sky); -1 = nothing new. */
    int (*take_reports)(void *ctx, traffic_report_t *out, size_t max);
    /** Area to fetch, after a new fix or a range change. */
    void (*set_area)(void *ctx, float lat_deg, float lon_deg, float range_nm);
    /** Look up the route of callsign (the selected aircraft). */
    void (*request_route)(void *ctx, const char *callsign);
    /** A finished lookup: callsign (cap >= 9) and route; route->valid is
     *  false when the service knows no route. */
    bool (*take_route)(void *ctx, char *callsign, size_t cap, traffic_route_t *route);
    /** The user asked to locate again (Settings > Location). */
    void (*relocate)(void *ctx);
    void *ctx;
} ps_platform_t;

/** Compass reading from the board sensors. */
typedef struct {
    float heading_deg;      /**< Magnetic heading of the direction the user faces, 0..360. */
    bool valid;             /**< false while the board moves fast or the sensor fails. */
    bool calibrated;        /**< Hard-iron calibration known (turn the board once). */
    bool disturbed;         /**< Field strength far off: a magnet or metal nearby. */
} ps_heading_t;

/** Vibration patterns. */
typedef enum {
    PS_HAPTIC_TICK = 0,     /**< Short click (mode change). */
    PS_HAPTIC_ALERT,        /**< Overhead alert. */
} ps_haptic_t;

/** Board sensors and feedback, polled from the frame timer like
 *  ps_platform_t. Every hook must return at once; all are optional. */
typedef struct {
    /** New compass reading since the last call? Then fill *out. */
    bool (*take_heading)(void *ctx, ps_heading_t *out);
    /** Queue a vibration (never blocks). */
    void (*haptic)(void *ctx, ps_haptic_t pattern);
    /** Short presses of the AI button since the last call. */
    unsigned (*take_presses)(void *ctx);
    void *ctx;
} ps_sensors_t;

/** Initial state; copied by app_plane_spotter_create(). */
typedef struct {
    app_plane_spotter_settings_t settings;  /**< Out-of-range values are clamped. */
    bool demo_traffic;      /**< Built-in simulated traffic instead of a live feed. */
    const ps_platform_t *platform;  /**< Live data hooks (copied); NULL = none. */
    const ps_sensors_t *sensors;    /**< Compass, motor, button (copied); NULL = none. */
    uint32_t demo_seed;     /**< Simulator seed; 0 = default scenario. */
    const char *version;    /**< Shown in Settings; copied; may be NULL. */
    app_plane_spotter_settings_cb_t settings_changed;   /**< Optional. */
    void *settings_ctx;
} app_plane_spotter_config_t;


/** Create the controller on ui; ui must outlive it. Clears *out on failure. */
esp_gsp_err_t app_plane_spotter_create(esp_gsp_handle_t ui, const app_plane_spotter_config_t *config,
                                       app_plane_spotter_handle_t *out);

/** Apply a new observer fix. UI task only (GSP callback, timer or before dispatch). */
esp_gsp_err_t app_plane_spotter_set_location(app_plane_spotter_handle_t handle, const ps_location_t *loc);

/** Current range in NM (UI task only). */
float app_plane_spotter_range_nm(app_plane_spotter_handle_t handle);

/** Aircraft currently in the table (UI task only; diagnostics). */
unsigned app_plane_spotter_aircraft_count(app_plane_spotter_handle_t handle);

/** Detach callbacks and free. Quiesce GSP dispatch first; clears *handle. */
esp_gsp_err_t app_plane_spotter_destroy(app_plane_spotter_handle_t *handle);

#ifdef __cplusplus
}
#endif
