// SPDX-License-Identifier: Apache-2.0
#include "app_geo.h"

#include <math.h>

#define DEG2RAD 0.017453292519943295f
#define RAD2DEG 57.29577951308232f

float geo_wrap360(float deg)
{
    deg = fmodf(deg, 360.0f);
    return deg < 0.0f ? deg + 360.0f : deg;
}

float geo_heading_diff(float a_deg, float b_deg)
{
    const float d = geo_wrap360(a_deg - b_deg);
    return d > 180.0f ? d - 360.0f : d;
}

void geo_origin_init(geo_origin_t *origin, float lat_deg, float lon_deg, float elev_m)
{
    origin->lat_deg = lat_deg;
    origin->lon_deg = lon_deg;
    origin->elev_m = elev_m;
    origin->cos_lat = cosf(lat_deg * DEG2RAD);
}

void geo_enu_nm(const geo_origin_t *origin, float lat_deg, float lon_deg,
                float *east_nm, float *north_nm)
{
    float dlon = lon_deg - origin->lon_deg;
    /* Keep the antimeridian from producing a 21600 NM jump. */
    if (dlon > 180.0f) {
        dlon -= 360.0f;
    } else if (dlon < -180.0f) {
        dlon += 360.0f;
    }
    *east_nm = dlon * origin->cos_lat * GEO_NM_PER_DEG_LAT;
    *north_nm = (lat_deg - origin->lat_deg) * GEO_NM_PER_DEG_LAT;
}

void geo_dist_brg(const geo_origin_t *origin, float lat_deg, float lon_deg,
                  float *dist_nm, float *brg_deg)
{
    float e, n;
    geo_enu_nm(origin, lat_deg, lon_deg, &e, &n);
    if (dist_nm) {
        *dist_nm = sqrtf(e * e + n * n);
    }
    if (brg_deg) {
        *brg_deg = geo_wrap360(atan2f(e, n) * RAD2DEG);
    }
}

float geo_gc_nm(float lat1_deg, float lon1_deg, float lat2_deg, float lon2_deg)
{
    /* Haversine: stable for short distances in single precision. */
    const float f1 = lat1_deg * DEG2RAD, f2 = lat2_deg * DEG2RAD;
    const float sdf = sinf((f2 - f1) * 0.5f);
    const float sdl = sinf((lon2_deg - lon1_deg) * DEG2RAD * 0.5f);
    float a = sdf * sdf + cosf(f1) * cosf(f2) * sdl * sdl;
    a = a > 1.0f ? 1.0f : a;
    return 2.0f * GEO_EARTH_RADIUS_NM * asinf(sqrtf(a));
}

float geo_gc_brg(float lat1_deg, float lon1_deg, float lat2_deg, float lon2_deg)
{
    const float f1 = lat1_deg * DEG2RAD, f2 = lat2_deg * DEG2RAD;
    const float dl = (lon2_deg - lon1_deg) * DEG2RAD;
    const float y = sinf(dl) * cosf(f2);
    const float x = cosf(f1) * sinf(f2) - sinf(f1) * cosf(f2) * cosf(dl);
    return geo_wrap360(atan2f(y, x) * RAD2DEG);
}

void geo_dead_reckon(float *lat_deg, float *lon_deg, float gs_kt, float trk_deg, float dt_s)
{
    const float nm = gs_kt * dt_s / 3600.0f;
    const float t = trk_deg * DEG2RAD;
    const float dlat = nm * cosf(t) / GEO_NM_PER_DEG_LAT;
    /* Mid-latitude keeps long steps consistent with the local projection. */
    const float c = cosf((*lat_deg + dlat * 0.5f) * DEG2RAD);
    *lat_deg += dlat;
    if (c > 1e-4f) {
        *lon_deg += nm * sinf(t) / (GEO_NM_PER_DEG_LAT * c);
    }
}

float geo_elevation_deg(const geo_origin_t *origin, float dist_nm, float alt_ft, bool on_ground)
{
    const float d_m = dist_nm * GEO_M_PER_NM;
    const float h_m = (on_ground ? 0.0f : alt_ft * GEO_M_PER_FT) - origin->elev_m;
    /* Standard optical refraction: effective earth radius 7/6 of the real one. */
    const float drop_m = d_m * d_m / (2.0f * GEO_REFRACTION_K * GEO_EARTH_RADIUS_NM * GEO_M_PER_NM);
    return atan2f(h_m - drop_m, d_m > 1.0f ? d_m : 1.0f) * RAD2DEG;
}

bool geo_cpa(float east_nm, float north_nm, float gs_kt, float trk_deg,
             float *t_min, float *d_nm, bool *past)
{
    const float t = trk_deg * DEG2RAD;
    const float ve = gs_kt * sinf(t) / 60.0f; /* NM per minute */
    const float vn = gs_kt * cosf(t) / 60.0f;
    const float vv = ve * ve + vn * vn;
    if (vv < 1e-6f) {
        return false;
    }
    float tm = -(east_nm * ve + north_nm * vn) / vv;
    *past = tm <= 0.0f;
    if (tm < 0.0f) {
        tm = 0.0f;
    }
    const float e = east_nm + ve * tm, n = north_nm + vn * tm;
    *t_min = tm;
    *d_nm = sqrtf(e * e + n * n);
    return true;
}

uint8_t geo_clock_position(float brg_deg, float facing_deg)
{
    const float rel = geo_wrap360(brg_deg - facing_deg);
    const int clk = (int)(rel / 30.0f + 0.5f) % 12;
    return (uint8_t)(clk == 0 ? 12 : clk);
}

uint32_t geo_alt_color(float alt_ft, bool on_ground)
{
    static const struct {
        float ft;
        uint8_t r, g, b;
    } stops[] = {
        {0.0f, 255, 120, 60}, {10000.0f, 255, 210, 63}, {20000.0f, 110, 220, 110},
        {30000.0f, 60, 200, 235}, {40000.0f, 180, 140, 255},
    };
    if (on_ground) {
        return 0x8A929Cu;
    }
    const unsigned n = sizeof(stops) / sizeof(stops[0]);
    if (alt_ft <= stops[0].ft) {
        alt_ft = stops[0].ft;
    }
    for (unsigned i = 1; i < n; ++i) {
        if (alt_ft <= stops[i].ft) {
            const float k = (alt_ft - stops[i - 1].ft) / (stops[i].ft - stops[i - 1].ft);
            const uint32_t r = (uint32_t)(stops[i - 1].r + (stops[i].r - stops[i - 1].r) * k + 0.5f);
            const uint32_t g = (uint32_t)(stops[i - 1].g + (stops[i].g - stops[i - 1].g) * k + 0.5f);
            const uint32_t b = (uint32_t)(stops[i - 1].b + (stops[i].b - stops[i - 1].b) * k + 0.5f);
            return (r << 16) | (g << 8) | b;
        }
    }
    return ((uint32_t)stops[n - 1].r << 16) | ((uint32_t)stops[n - 1].g << 8) | stops[n - 1].b;
}
