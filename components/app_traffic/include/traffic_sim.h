// SPDX-License-Identifier: Apache-2.0
#pragma once

/* Simulated traffic for the PC simulator, demos and store images. It behaves
 * like a feed: it keeps its own "true" aircraft and emits position reports at
 * the feed interval, so the table, interpolation and drawing run the same code
 * path as with real data. Deterministic for a given seed. */

#include <stdint.h>

#include "app_traffic.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TRAFFIC_SIM_MAX 40

/** Airport used by the simulator and for map labels (real coordinates). */
typedef struct {
    char code[4];           /**< IATA */
    char icao[5];
    const char *name;
    float lat, lon;
    float rwy_deg;          /**< Main runway true heading; 0 = not drawn. */
} traffic_airport_t;

typedef struct {
    traffic_report_t ac[TRAFFIC_SIM_MAX];
    traffic_route_t route[TRAFFIC_SIM_MAX];
    uint8_t kind[TRAFFIC_SIM_MAX];
    uint16_t count;
    uint32_t seed;
    float home_lat, home_lon;
} traffic_sim_t;

/** Start a scenario around the observer. seed 0 picks the default. */
void traffic_sim_init(traffic_sim_t *sim, float home_lat, float home_lon, uint32_t seed);

/** Advance the simulated truth by dt_s seconds (respawns aircraft that land or leave). */
void traffic_sim_step(traffic_sim_t *sim, float dt_s);

/** Emit one report per aircraft into the table, as a feed poll would. */
void traffic_sim_emit(const traffic_sim_t *sim, traffic_t *table, uint32_t now_ms);

/** Force an emergency squawk on the departure closest to home (scenario). */
void traffic_sim_emergency(traffic_sim_t *sim);

/** Airports known to the simulator / map; *count receives the length. */
const traffic_airport_t *traffic_airports(unsigned *count);

#ifdef __cplusplus
}
#endif
