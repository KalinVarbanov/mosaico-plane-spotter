// SPDX-License-Identifier: Apache-2.0
#pragma once

/* World Magnetic Model (WMM2025, NOAA/NCEI) for Plane Spotter: magnetic
 * declination, so compass headings can be shown in degrees true.
 * C99 + libm, no allocation, no state, no IDF. */

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Main field at a point. Angles in degrees, field in nT. */
typedef struct {
    float declination;  /**< D: true north to magnetic north, east positive */
    float inclination;  /**< I: dip below horizontal, down positive */
    float x, y, z;      /**< north, east, down */
    float h, f;         /**< horizontal and total intensity */
} wmm_field_t;

/** First and last decimal year of the model (2025.0 .. 2030.0). */
float wmm_valid_from(void);
float wmm_valid_to(void);

/** Field at geodetic latitude/longitude (degrees, WGS-84), height above the
 *  ellipsoid (km) and decimal year. The year is clamped to the valid span;
 *  latitude is clamped to +/-89.999 (the model is singular at the poles).
 *  Returns false only for non-finite input. */
bool wmm_field(double lat_deg, double lon_deg, double height_km, float year, wmm_field_t *out);

/** Declination in degrees (true = magnetic + declination), 0 on bad input. */
float wmm_declination(double lat_deg, double lon_deg, double height_km, float year);

/** Decimal year (middle of the day) from a __DATE__ string ("Dec  4 2026"),
 *  or 0 if it does not parse. */
float wmm_year_from_date(const char *date);

#ifdef __cplusplus
}
#endif
