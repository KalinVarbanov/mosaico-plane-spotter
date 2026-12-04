// SPDX-License-Identifier: Apache-2.0
/* Host test for app_geo. Build and run from the project folder:
 *   gcc -O2 -Wall -Wextra -Icomponents/app_geo/include components/app_geo/app_geo.c \
 *       components/app_geo/test/test_app_geo.c -lm -o build-test/test_app_geo.exe
 */
#include <math.h>
#include <stdio.h>

#include "app_geo.h"

static int failures;

static void near(const char *what, float got, float want, float tol)
{
    const int ok = fabsf(got - want) <= tol;
    printf("%-4s %-38s got %10.4f want %10.4f (±%g)\n", ok ? "ok" : "FAIL", what, got, want, tol);
    failures += !ok;
}

int main(void)
{
    /* Sofia centre; LBSF and EGLL are real coordinates. */
    geo_origin_t home;
    geo_origin_init(&home, 42.6977f, 23.3219f, 550.0f);

    /* References computed in double precision (haversine, R = 3440.065 NM). */
    near("gc LBSF-EGLL NM", geo_gc_nm(42.6952f, 23.4062f, 51.47f, -0.4543f), 1101.579f, 0.5f);
    near("gc bearing LBSF-EGLL", geo_gc_brg(42.6952f, 23.4062f, 51.47f, -0.4543f), 306.822f, 0.05f);

    /* 100 NM north-east in 1 s steps (as on the device). The flat projection
     * is the documented approximation: within 1 % at 100 NM. */
    float lat = home.lat_deg, lon = home.lon_deg;
    for (int i = 0; i < 60; ++i) {
        geo_dead_reckon(&lat, &lon, 6000.0f, 45.0f, 1.0f);
    }
    float d, b;
    geo_dist_brg(&home, lat, lon, &d, &b);
    near("dead reckon 100 NM: flat distance", d, 100.0f, 1.0f);
    near("dead reckon 100 NM: bearing", b, 45.0f, 0.6f);
    near("dead reckon 100 NM: great circle", geo_gc_nm(home.lat_deg, home.lon_deg, lat, lon), 100.0f, 0.5f);

    /* 480 kt for 60 s = 8 NM. */
    lat = home.lat_deg;
    lon = home.lon_deg;
    geo_dead_reckon(&lat, &lon, 480.0f, 270.0f, 60.0f);
    geo_dist_brg(&home, lat, lon, &d, &b);
    near("480 kt for 1 min", d, 8.0f, 0.01f);
    near("track 270 -> bearing 270", b, 270.0f, 0.1f);

    /* Elevation references: double precision, refraction factor 7/6. */
    near("elevation FL350 at 10 NM", geo_elevation_deg(&home, 10.0f, 35000.0f, false), 28.594f, 0.02f);
    near("elevation on ground at 5 NM is negative", geo_elevation_deg(&home, 5.0f, 0.0f, true) < 0.0f, 1.0f, 0.0f);
    /* Curvature with refraction: FL350 at 200 NM is just above the horizon. */
    near("elevation FL350 at 200 NM", geo_elevation_deg(&home, 200.0f, 35000.0f, false), 0.1375f, 0.02f);

    /* CPA: 10 NM south, flying north at 300 kt passes overhead in 2 min. */
    float t, dd;
    bool past;
    near("cpa moving", geo_cpa(0.0f, -10.0f, 300.0f, 0.0f, &t, &dd, &past), 1.0f, 0.0f);
    near("cpa time min", t, 2.0f, 0.01f);
    near("cpa distance", dd, 0.0f, 0.01f);
    /* Offset 3 NM east, heading north from 10 NM south -> passes 3 NM abeam. */
    geo_cpa(3.0f, -10.0f, 300.0f, 0.0f, &t, &dd, &past);
    near("cpa abeam distance", dd, 3.0f, 0.01f);
    geo_cpa(0.0f, 10.0f, 300.0f, 0.0f, &t, &dd, &past);
    near("cpa moving away", past, 1.0f, 0.0f);
    near("cpa stationary", geo_cpa(1.0f, 1.0f, 0.0f, 0.0f, &t, &dd, &past), 0.0f, 0.0f);

    /* Clock positions. */
    near("clock dead ahead", geo_clock_position(40.0f, 40.0f), 12.0f, 0.0f);
    near("clock 2 o'clock", geo_clock_position(100.0f, 40.0f), 2.0f, 0.0f);
    near("clock behind", geo_clock_position(220.0f, 40.0f), 6.0f, 0.0f);
    near("clock wrap 11", geo_clock_position(10.0f, 40.0f), 11.0f, 0.0f);

    /* Colours match the mockup stops. */
    near("colour ground", (float)geo_alt_color(0.0f, true), (float)0x8A929C, 0.0f);
    near("colour FL200", (float)geo_alt_color(20000.0f, false), (float)0x6EDC6E, 0.0f);
    near("colour above FL400 clamps", (float)geo_alt_color(45000.0f, false), (float)0xB48CFF, 0.0f);

    /* Antimeridian: 179.9E seen from 179.9W is 0.2 deg west, not 359.8 east. */
    geo_origin_t date_line;
    geo_origin_init(&date_line, 0.0f, -179.9f, 0.0f);
    float e, n;
    geo_enu_nm(&date_line, 0.0f, 179.9f, &e, &n);
    near("antimeridian east offset", e, -12.0f, 0.05f);

    printf("%s (%d failure%s)\n", failures ? "FAILED" : "ALL OK", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
