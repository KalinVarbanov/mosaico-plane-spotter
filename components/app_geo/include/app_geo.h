// SPDX-License-Identifier: Apache-2.0
#pragma once

/* Portable flight geometry for Plane Spotter (libm only, single precision).
 * Units are aviation units throughout: NM, kt, ft, fpm, degrees true.
 * Contracts and accuracy notes: ../README.md. */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GEO_NM_PER_DEG_LAT 60.0f
#define GEO_EARTH_RADIUS_NM 3440.065f
#define GEO_M_PER_FT 0.3048f
#define GEO_M_PER_NM 1852.0f
#define GEO_REFRACTION_K (7.0f / 6.0f) /**< Effective earth radius factor (optical). */

/** Observer position; precomputes cos(latitude) for the local projection. */
typedef struct {
    float lat_deg;      /**< -90..90 */
    float lon_deg;      /**< -180..180 */
    float elev_m;       /**< Observer elevation above sea level, metres. */
    float cos_lat;      /**< Cached cos(lat_deg); set by geo_origin_init(). */
} geo_origin_t;

/** Fill origin; elev_m may be 0 when unknown. */
void geo_origin_init(geo_origin_t *origin, float lat_deg, float lon_deg, float elev_m);

/** Local flat projection: NM east/north of the origin (good to ~250 NM). */
void geo_enu_nm(const geo_origin_t *origin, float lat_deg, float lon_deg,
                float *east_nm, float *north_nm);

/** Distance (NM) and bearing (0..360 degrees true) from the origin, flat. */
void geo_dist_brg(const geo_origin_t *origin, float lat_deg, float lon_deg,
                  float *dist_nm, float *brg_deg);

/** Great-circle distance in NM between two points (route progress). */
float geo_gc_nm(float lat1_deg, float lon1_deg, float lat2_deg, float lon2_deg);

/** Initial great-circle bearing 0..360 degrees from point 1 to point 2. */
float geo_gc_brg(float lat1_deg, float lon1_deg, float lat2_deg, float lon2_deg);

/** Advance a position by ground speed and track over dt_s seconds (may be < 0). */
void geo_dead_reckon(float *lat_deg, float *lon_deg, float gs_kt, float trk_deg, float dt_s);

/** Elevation angle above the observer's horizon, degrees (-90..90), including
 *  earth curvature and standard refraction. alt_ft is barometric altitude; on_ground forces 0 ft. */
float geo_elevation_deg(const geo_origin_t *origin, float dist_nm, float alt_ft, bool on_ground);

/** Closest point of approach of a straight track to the origin.
 *  east/north: current offset (NM). Returns false when the aircraft is not
 *  moving. *t_min is 0 and *past is true when it is already moving away. */
bool geo_cpa(float east_nm, float north_nm, float gs_kt, float trk_deg,
             float *t_min, float *d_nm, bool *past);

/** Clock position 1..12 of a bearing relative to the observer's facing. */
uint8_t geo_clock_position(float brg_deg, float facing_deg);

/** Normalise any angle to 0..360. */
float geo_wrap360(float deg);

/** Smallest signed difference a - b in degrees, in (-180, 180]. */
float geo_heading_diff(float a_deg, float b_deg);

/** Altitude colour as RGB888 (0xRRGGBB): GND grey, then orange, yellow,
 *  green, cyan, violet at 0/10k/20k/30k/40k ft. Matches the design mockup. */
uint32_t geo_alt_color(float alt_ft, bool on_ground);

#ifdef __cplusplus
}
#endif
