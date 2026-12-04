// SPDX-License-Identifier: Apache-2.0
/* Host test for app_traffic and traffic_sim. From the project folder:
 *   gcc -O2 -Wall -Wextra -Icomponents/app_geo/include -Icomponents/app_traffic/include \
 *       components/app_geo/app_geo.c components/app_traffic/app_traffic.c \
 *       components/app_traffic/traffic_sim.c components/app_traffic/test/test_app_traffic.c \
 *       -lm -o build-test/test_app_traffic.exe
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app_traffic.h"
#include "traffic_sim.h"

static int failures;

static void check(const char *what, int ok)
{
    printf("%-4s %s\n", ok ? "ok" : "FAIL", what);
    failures += !ok;
}

static traffic_t table;     /* ~60 KB: static, like the controller's instance */
static traffic_sim_t sim;

int main(void)
{
    geo_origin_t home;
    geo_origin_init(&home, 42.6977f, 23.3219f, 550.0f);
    traffic_init(&table);

    /* Insert, update, invalid. */
    traffic_report_t r = {.icao = 0x4CA7B5, .lat_deg = 42.8f, .lon_deg = 23.3f, .alt_ft = 35000,
                          .gs_kt = 480, .trk_deg = 90, .squawk = 4521};
    strcpy(r.callsign, "WZZ4371");
    check("insert", traffic_update(&table, &r, 1000) != NULL && table.count == 1);
    r.alt_ft = 35100;
    check("update same ICAO keeps one entry", traffic_update(&table, &r, 2000) && table.count == 1);
    check("find", traffic_find(&table, 0x4CA7B5)->r.alt_ft == 35100.0f);
    traffic_report_t bad = r;
    bad.icao = 0;
    check("reject ICAO 0", traffic_update(&table, &bad, 2000) == NULL);
    bad = r;
    bad.icao = 1;
    bad.lat_deg = 95.0f;
    check("reject latitude out of range", traffic_update(&table, &bad, 2000) == NULL);

    /* Feed lag: a 2 s old report at 480 kt is moved 0.267 NM forward. */
    traffic_report_t lag = r;
    lag.icao = 0x111111;
    lag.age_s = 2.0f;
    traffic_ac_t *la = traffic_update(&table, &lag, 2000);
    geo_origin_t at_report;
    geo_origin_init(&at_report, r.lat_deg, r.lon_deg, 0);
    float d;
    geo_dist_brg(&at_report, la->r.lat_deg, la->r.lon_deg, &d, NULL);
    check("feed lag compensation 0.267 NM", fabsf(d - 480.0f * 2.0f / 3600.0f) < 0.002f);

    /* Dead reckoning + climb + trail sampling. */
    traffic_ac_t *a = traffic_find(&table, 0x4CA7B5);
    a->r.vs_fpm = 1200;
    const float lon0 = a->r.lon_deg;
    for (int i = 0; i < 100; ++i) {
        traffic_advance(&table, 0.1f); /* 10 s */
    }
    check("moves east", a->r.lon_deg > lon0);
    check("climbs 200 ft in 10 s", fabsf(a->r.alt_ft - 35300.0f) < 1.0f);
    check("trail sampled every 4 s", a->trail_count == 3);

    /* Emergency. */
    r.squawk = 7700;
    check("7700 is emergency", traffic_is_emergency(&r));
    r.squawk = 7000;
    check("7000 is not", !traffic_is_emergency(&r));

    /* Expiry with clock wrap. */
    traffic_init(&table);
    r.icao = 0xABCDEF;
    traffic_update(&table, &r, 0xFFFFFF00u);
    check("not expired across wrap", traffic_expire(&table, 0x00000100u, 60000) == 0);
    check("expired after timeout", traffic_expire(&table, 0x00000100u + 61000u, 60000) == 1 && table.count == 0);

    /* Table full. */
    traffic_init(&table);
    for (uint32_t i = 1; i <= TRAFFIC_MAX + 5; ++i) {
        r.icao = i;
        traffic_update(&table, &r, 0);
    }
    check("full table keeps TRAFFIC_MAX, counts drops", table.count == TRAFFIC_MAX && table.dropped == 5);

    /* Simulator: deterministic, plausible, survives an hour. */
    traffic_init(&table);
    traffic_sim_init(&sim, home.lat_deg, home.lon_deg, 0);
    check("sim spawns 28 aircraft", sim.count == 28);
    traffic_sim_emit(&sim, &table, 0);
    check("sim emits into table", table.count == 28);
    const traffic_ac_t *sorted[TRAFFIC_MAX];
    const size_t n = traffic_by_distance(&table, &home, sorted, TRAFFIC_MAX);
    float prev = -1.0f;
    int ordered = 1;
    for (size_t i = 0; i < n; ++i) {
        geo_dist_brg(&home, sorted[i]->r.lat_deg, sorted[i]->r.lon_deg, &d, NULL);
        ordered &= d >= prev;
        prev = d;
    }
    check("sorted by distance", n == 28 && ordered);
    int within = 0, with_route = 0;
    for (size_t i = 0; i < n; ++i) {
        geo_dist_brg(&home, sorted[i]->r.lat_deg, sorted[i]->r.lon_deg, &d, NULL);
        within += d < 250.0f;
        with_route += sorted[i]->route.valid;
    }
    check("most aircraft within 250 NM", within >= 24);
    check("routes attached (all but the helicopter)", with_route == 27);

    float p, flown, left;
    check("route progress of a route aircraft",
          traffic_route_progress(sorted[0]->route.valid ? sorted[0] : sorted[1], &p, &flown, &left) &&
          p >= 0.0f && p <= 1.0f && left > 0.0f);

    uint32_t now = 0;
    int sane = 1;
    for (int s = 0; s < 3600; ++s) { /* one hour, 1 s steps, poll every 2 s */
        traffic_sim_step(&sim, 1.0f);
        traffic_advance(&table, 1.0f);
        now += 1000;
        if (s % 2 == 0) {
            traffic_sim_emit(&sim, &table, now);
        }
        traffic_expire(&table, now, 60000);
        for (unsigned i = 0; i < sim.count; ++i) {
            sane &= sim.ac[i].alt_ft >= 0.0f && sim.ac[i].alt_ft <= 45000.0f && sim.ac[i].gs_kt < 700.0f;
        }
    }
    check("one simulated hour: values stay sane", sane);
    check("one simulated hour: table bounded", table.count >= 20 && table.count <= 80);

    traffic_sim_t again;
    traffic_sim_init(&again, home.lat_deg, home.lon_deg, 0);
    traffic_sim_t first;
    traffic_sim_init(&first, home.lat_deg, home.lon_deg, 0);
    check("deterministic for a seed", memcmp(&again, &first, sizeof(first)) == 0);

    check("airline from callsign", traffic_airline_name("WZZ4321") && !strcmp(traffic_airline_name("WZZ4321"), "Wizz Air"));
    check("no airline for a registration", traffic_airline_name("LZHAB") == NULL && traffic_airline_name("") == NULL);
    check("type name", traffic_type_name("A21N") && !strcmp(traffic_type_name("A21N"), "Airbus A321neo"));
    check("unknown type", traffic_type_name("ZZZZ") == NULL && traffic_type_name("A3") == NULL);
    traffic_init(&table);
    r.icao = 0x123456;
    strcpy(r.callsign, "WZZ1");
    traffic_ac_t *ra = traffic_update(&table, &r, 0);
    ra->route.valid = true;
    traffic_update(&table, &r, 1000);
    check("same callsign keeps the route", ra->route.valid);
    strcpy(r.callsign, "WZZ2");
    traffic_update(&table, &r, 2000);
    check("new callsign clears the route", !ra->route.valid);
    const traffic_route_t mst_ord = {.from_lat = 50.92f, .from_lon = 5.78f, .to_lat = 41.98f, .to_lon = -87.90f,
                                     .valid = true};
    const traffic_route_t sof_ber = {.from_lat = 42.70f, .from_lon = 23.41f, .to_lat = 52.36f, .to_lon = 13.50f,
                                     .valid = true};
    check("route through Sofia is plausible", traffic_route_plausible(&sof_ber, 44.0f, 22.0f));
    check("Maastricht-Chicago over Sofia is not", !traffic_route_plausible(&mst_ord, 42.8f, 23.1f));
    check("near the departure airport is plausible", traffic_route_plausible(&mst_ord, 51.0f, 5.5f));
    check("sim routes carry city names", first.route[0].from_name[0] != '\0' && first.route[0].to_name[0] != '\0');

    printf("%s (%d failure%s)\n", failures ? "FAILED" : "ALL OK", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
