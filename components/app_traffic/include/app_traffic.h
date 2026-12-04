// SPDX-License-Identifier: Apache-2.0
#pragma once

/* Portable aircraft table for Plane Spotter: merge position reports, move
 * aircraft between reports (dead reckoning), keep short trails, expire stale
 * entries. No allocation after traffic_init(); single owner (see README). */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "app_geo.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TRAFFIC_MAX 256             /* adsb.lol returns ~100-300 within 250 NM over Europe */
#define TRAFFIC_TRAIL_LEN 24        /* trail points per aircraft */
#define TRAFFIC_TRAIL_PERIOD_S 4.0f /* seconds between trail points */
#define TRAFFIC_CODE_LEN 5          /* IATA/ICAO airport code + NUL */
#define TRAFFIC_PLACE_LEN 32        /* airport city, shown under the code (UTF-8, cut on a character) */

/** One position report, as decoded from a feed (or produced by the simulator). */
typedef struct {
    uint32_t icao;          /**< 24-bit ICAO address; 0 is invalid. */
    char callsign[9];       /**< Trimmed, may be empty. */
    char type[5];           /**< ICAO type designator, e.g. "A21N"; may be empty. */
    char reg[11];           /**< Registration; may be empty. */
    float lat_deg, lon_deg;
    float alt_ft;           /**< Barometric altitude; ignored when on_ground. */
    float gs_kt;
    float trk_deg;
    float vs_fpm;
    uint16_t squawk;        /**< Octal digits as decimal, e.g. 7700; 0 = unknown. */
    bool on_ground;
    bool rotorcraft;        /**< ADS-B emitter category A7. */
    float age_s;            /**< Seconds since the position was measured (feed lag). */
} traffic_report_t;

/** Route attached to an aircraft (from adsbdb or the simulator). */
typedef struct {
    char from[TRAFFIC_CODE_LEN], to[TRAFFIC_CODE_LEN];
    char from_name[TRAFFIC_PLACE_LEN], to_name[TRAFFIC_PLACE_LEN];
    float from_lat, from_lon, to_lat, to_lon;
    bool valid;
} traffic_route_t;

/** Aircraft entry. Read-only for users of the table. */
typedef struct {
    traffic_report_t r;     /**< Last report, with lat/lon/alt advanced to "now". */
    traffic_route_t route;
    uint32_t last_ms;       /**< Clock time of the last report. */
    float trail[TRAFFIC_TRAIL_LEN][2]; /**< lat, lon; ring buffer, oldest at trail_head. */
    uint8_t trail_count, trail_head;
    float trail_timer_s;
    bool used;
} traffic_ac_t;

/** Scratch item for distance sorting (instance-owned, not on the stack). */
typedef struct {
    float d;
    const traffic_ac_t *a;
} traffic_sort_item_t;

typedef struct {
    traffic_ac_t ac[TRAFFIC_MAX];
    uint16_t count;         /**< Used entries (slots may have holes). */
    uint32_t dropped;       /**< Reports rejected because the table was full. */
    traffic_sort_item_t sort_scratch[TRAFFIC_MAX];
} traffic_t;

void traffic_init(traffic_t *t);

/** Insert or update by ICAO address at clock time now_ms. Returns the entry
 *  or NULL when the table is full or the report is invalid. */
traffic_ac_t *traffic_update(traffic_t *t, const traffic_report_t *rep, uint32_t now_ms);

/** Move airborne aircraft by dt_s seconds and sample trails. */
void traffic_advance(traffic_t *t, float dt_s);

/** Remove entries without a report for longer than timeout_ms. Returns removed count. */
unsigned traffic_expire(traffic_t *t, uint32_t now_ms, uint32_t timeout_ms);

/** Find by ICAO address; NULL if absent. */
traffic_ac_t *traffic_find(traffic_t *t, uint32_t icao);

/** Emergency squawk 7500 / 7600 / 7700. */
bool traffic_is_emergency(const traffic_report_t *r);

/** Fill out[] with up to max entry pointers sorted by distance from origin;
 *  returns the number written. O(n log n), no allocation. */
size_t traffic_by_distance(traffic_t *t, const geo_origin_t *origin,
                           const traffic_ac_t **out, size_t max);

/** Route progress 0..1 along the great circle; false without a route. */
bool traffic_route_progress(const traffic_ac_t *ac, float *progress, float *flown_nm, float *left_nm);

/** True when an aircraft at lat/lon can be flying route: the detour via its
 *  position is at most 25 % + 60 NM longer than the direct great circle.
 *  Rejects stale or wrong callsign routes from route databases. */
bool traffic_route_plausible(const traffic_route_t *route, float lat_deg, float lon_deg);

/** Airline name from the ICAO prefix of a callsign ("WZZ123" -> "Wizz Air");
 *  NULL if unknown. Small built-in table; a live feed may supply better data. */
const char *traffic_airline_name(const char *callsign);

/** Model name of an ICAO type designator ("A21N" -> "Airbus A321neo"); NULL if unknown. */
const char *traffic_type_name(const char *type);

#ifdef __cplusplus
}
#endif
