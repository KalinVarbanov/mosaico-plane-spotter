// SPDX-License-Identifier: Apache-2.0
#include "traffic_sim.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Real airport coordinates (OurAirports, public domain). The first block is
 * drawn on the map; the rest are route endpoints. */
static const traffic_airport_t AIRPORTS[] = {
    {"SOF", "LBSF", "Sofia", 42.6952f, 23.4062f, 89},
    {"PDV", "LBPD", "Plovdiv", 42.0678f, 24.8508f, 122},
    {"VAR", "LBWN", "Varna", 43.2321f, 27.8251f, 94},
    {"BOJ", "LBBG", "Burgas", 42.5696f, 27.5152f, 42},
    {"GOZ", "LBGO", "G. Oryahovitsa", 43.1514f, 25.7129f, 89},
    {"SKP", "LWSK", "Skopje", 41.9616f, 21.6214f, 162},
    {"SKG", "LGTS", "Thessaloniki", 40.5197f, 22.9709f, 100},
    {"BEG", "LYBE", "Belgrade", 44.8184f, 20.3091f, 120},
    {"OTP", "LROP", "Bucharest", 44.5711f, 26.0850f, 85},
    {"INI", "LYNI", "Nis", 43.3373f, 21.8537f, 116},
    {"LHR", "EGLL", "London", 51.4700f, -0.4543f, 0},
    {"LTN", "EGGW", "Luton", 51.8747f, -0.3683f, 0},
    {"CDG", "LFPG", "Paris", 49.0097f, 2.5479f, 0},
    {"IST", "LTFM", "Istanbul", 41.2753f, 28.7519f, 0},
    {"FRA", "EDDF", "Frankfurt", 50.0379f, 8.5622f, 0},
    {"DXB", "OMDB", "Dubai", 25.2532f, 55.3657f, 0},
    {"VIE", "LOWW", "Vienna", 48.1103f, 16.5697f, 0},
    {"ATH", "LGAV", "Athens", 37.9364f, 23.9445f, 0},
    {"DOH", "OTHH", "Doha", 25.2731f, 51.6081f, 0},
    {"MUC", "EDDM", "Munich", 48.3538f, 11.7861f, 0},
    {"WAW", "EPWA", "Warsaw", 52.1657f, 20.9671f, 0},
    {"BUD", "LHBP", "Budapest", 47.4369f, 19.2556f, 0},
    {"TLV", "LLBG", "Tel Aviv", 32.0055f, 34.8854f, 0},
    {"AMS", "EHAM", "Amsterdam", 52.3105f, 4.7683f, 0},
    {"FCO", "LIRF", "Rome", 41.8003f, 12.2389f, 0},
    {"LCA", "LCLK", "Larnaca", 34.8751f, 33.6249f, 0},
    {"CAI", "HECA", "Cairo", 30.1219f, 31.4056f, 0},
    {"BER", "EDDB", "Berlin", 52.3667f, 13.5033f, 0},
    {"MAD", "LEMD", "Madrid", 40.4719f, -3.5626f, 0},
};
#define AIRPORT_COUNT (sizeof(AIRPORTS) / sizeof(AIRPORTS[0]))
#define HOME_AIRPORT 0  /* SOF: departures/arrivals use it */

typedef struct {
    const char *icao_airline;
    const char *type;
    const char *reg_prefix;
    bool short_haul;
} fleet_t;

static const fleet_t FLEET[] = {
    {"WZZ", "A21N", "LZ-", true}, {"LZB", "BCS3", "LZ-", true}, {"RYR", "B38M", "EI-", true},
    {"THY", "A321", "TC-", true}, {"DLH", "A20N", "D-A", true}, {"AFR", "A319", "F-G", true},
    {"AUA", "A320", "OE-L", true}, {"LOT", "E195", "SP-L", true}, {"BAW", "A320", "G-E", true},
    {"TRA", "B738", "PH-H", true}, {"ITY", "A20N", "EI-D", true},
    {"UAE", "B77W", "A6-", false}, {"QTR", "A359", "A7-", false}, {"ELY", "B789", "4X-E", false},
    {"UPS", "B763", "N3", false},
};
#define FLEET_COUNT (sizeof(FLEET) / sizeof(FLEET[0]))

static const uint8_t PAIRS[][2] = {   /* indexes into AIRPORTS (overflights) */
    {10, 15}, {14, 18}, {23, 22}, {16, 13}, {19, 25}, {20, 26}, {27, 22}, {12, 15},
    {21, 17}, {28, 13}, {24, 8}, {11, 2},
};
#define PAIR_COUNT (sizeof(PAIRS) / sizeof(PAIRS[0]))
static const uint8_t SOF_DEST[] = {11, 12, 14, 16, 13, 17, 19, 20, 23, 27, 28, 10};
#define SOF_DEST_COUNT (sizeof(SOF_DEST) / sizeof(SOF_DEST[0]))

enum { KIND_DEP, KIND_ARR, KIND_OVER, KIND_HELI, KIND_GROUND };

#define DEG2RAD 0.017453292519943295f
#define RESPAWN_NM 300.0f

const traffic_airport_t *traffic_airports(unsigned *count)
{
    *count = (unsigned)AIRPORT_COUNT;
    return AIRPORTS;
}

/* Park-Miller minimal standard generator: identical sequence on every platform. */
static float rnd(traffic_sim_t *s)
{
    s->seed = (uint32_t)(((uint64_t)s->seed * 16807u) % 2147483647u);
    return (float)s->seed / 2147483647.0f;
}

static unsigned pick(traffic_sim_t *s, unsigned n)
{
    unsigned i = (unsigned)(rnd(s) * (float)n);
    return i < n ? i : n - 1;
}

static void set_route(traffic_route_t *rt, unsigned from, unsigned to)
{
    snprintf(rt->from, sizeof(rt->from), "%s", AIRPORTS[from].code);
    snprintf(rt->to, sizeof(rt->to), "%s", AIRPORTS[to].code);
    snprintf(rt->from_name, sizeof(rt->from_name), "%s", AIRPORTS[from].name);
    snprintf(rt->to_name, sizeof(rt->to_name), "%s", AIRPORTS[to].name);
    rt->from_lat = AIRPORTS[from].lat;
    rt->from_lon = AIRPORTS[from].lon;
    rt->to_lat = AIRPORTS[to].lat;
    rt->to_lon = AIRPORTS[to].lon;
    rt->valid = true;
}

static void offset(float lat, float lon, float brg, float nm, float *out_lat, float *out_lon)
{
    *out_lat = lat;
    *out_lon = lon;
    geo_dead_reckon(out_lat, out_lon, nm * 3600.0f, brg, 1.0f);
}

static void identity(traffic_sim_t *s, traffic_report_t *a, const fleet_t *f)
{
    a->icao = 0x400000u + (uint32_t)(rnd(s) * 0x3FFFFF);
    snprintf(a->callsign, sizeof(a->callsign), "%s%u", f->icao_airline, 100 + pick(s, 8900));
    snprintf(a->type, sizeof(a->type), "%s", f->type);
    char tail[4];
    const unsigned n = strlen(f->reg_prefix) > 3 ? 2 : 3;
    for (unsigned i = 0; i < n; ++i) {
        tail[i] = (char)('A' + pick(s, 26));
    }
    tail[n] = '\0';
    snprintf(a->reg, sizeof(a->reg), "%s%s", f->reg_prefix, tail);
    unsigned sq = 0;
    for (int i = 0; i < 4; ++i) {
        sq = sq * 10 + (i == 0 ? 1 + pick(s, 6) : pick(s, 8)); /* octal digits */
    }
    a->squawk = (uint16_t)sq;
}

static void spawn(traffic_sim_t *s, unsigned i, uint8_t kind)
{
    traffic_report_t *a = &s->ac[i];
    traffic_route_t *rt = &s->route[i];
    memset(a, 0, sizeof(*a));
    memset(rt, 0, sizeof(*rt));
    s->kind[i] = kind;
    const traffic_airport_t *sof = &AIRPORTS[HOME_AIRPORT];

    if (kind == KIND_DEP || kind == KIND_ARR) {
        const fleet_t *f;
        do {
            f = &FLEET[pick(s, FLEET_COUNT)];
        } while (!f->short_haul);
        identity(s, a, f);
        const unsigned other = SOF_DEST[pick(s, SOF_DEST_COUNT)];
        const float brg_out = geo_gc_brg(sof->lat, sof->lon, AIRPORTS[other].lat, AIRPORTS[other].lon);
        const float d = 4.0f + rnd(s) * (kind == KIND_DEP ? 50.0f : 70.0f);
        offset(sof->lat, sof->lon, brg_out, d, &a->lat_deg, &a->lon_deg);
        if (kind == KIND_DEP) {
            set_route(rt, HOME_AIRPORT, other);
            a->trk_deg = brg_out;
            a->alt_ft = fminf(33000.0f, 2500.0f + d * 520.0f);
            a->vs_fpm = a->alt_ft > 30000.0f ? 600.0f : 1800.0f + rnd(s) * 800.0f;
            a->gs_kt = 210.0f + fminf(240.0f, d * 6.0f);
        } else {
            set_route(rt, other, HOME_AIRPORT);
            a->trk_deg = geo_wrap360(brg_out + 180.0f);
            a->alt_ft = fminf(36000.0f, 1800.0f + d * 330.0f);
            a->vs_fpm = -(900.0f + rnd(s) * 500.0f);
            a->gs_kt = 170.0f + fminf(280.0f, d * 4.5f);
        }
    } else if (kind == KIND_OVER) {
        identity(s, a, &FLEET[pick(s, FLEET_COUNT)]);
        unsigned p = pick(s, PAIR_COUNT);
        unsigned from = PAIRS[p][0], to = PAIRS[p][1];
        if (rnd(s) < 0.5f) {
            const unsigned tmp = from;
            from = to;
            to = tmp;
        }
        set_route(rt, from, to);
        /* Put it on the flat A->B line near home, then shift along/sideways. */
        geo_origin_t home;
        geo_origin_init(&home, s->home_lat, s->home_lon, 0.0f);
        float ae, an, be, bn;
        geo_enu_nm(&home, AIRPORTS[from].lat, AIRPORTS[from].lon, &ae, &an);
        geo_enu_nm(&home, AIRPORTS[to].lat, AIRPORTS[to].lon, &be, &bn);
        const float abe = be - ae, abn = bn - an, l2 = abe * abe + abn * abn;
        float t = -(ae * abe + an * abn) / l2 + (rnd(s) - 0.5f) * 2.0f * 180.0f / sqrtf(l2);
        t = fminf(0.95f, fmaxf(0.05f, t));
        const float pe = ae + abe * t + (rnd(s) - 0.5f) * 40.0f;
        const float pn = an + abn * t + (rnd(s) - 0.5f) * 40.0f;
        a->lat_deg = s->home_lat + pn / GEO_NM_PER_DEG_LAT;
        a->lon_deg = s->home_lon + pe / (GEO_NM_PER_DEG_LAT * home.cos_lat);
        a->trk_deg = geo_gc_brg(a->lat_deg, a->lon_deg, AIRPORTS[to].lat, AIRPORTS[to].lon);
        a->alt_ft = 31000.0f + (float)pick(s, 9) * 1000.0f;
        a->vs_fpm = rnd(s) < 0.15f ? (rnd(s) < 0.5f ? 1000.0f : -1000.0f) : 0.0f;
        a->gs_kt = 430.0f + rnd(s) * 70.0f;
    } else if (kind == KIND_HELI) {
        a->icao = 0x45A1C3;
        snprintf(a->callsign, sizeof(a->callsign), "LZHAB");
        snprintf(a->type, sizeof(a->type), "EC35");
        snprintf(a->reg, sizeof(a->reg), "LZ-HAB");
        a->squawk = 7000;
        offset(s->home_lat, s->home_lon, 225.0f, 3.0f, &a->lat_deg, &a->lon_deg);
        a->alt_ft = 1800.0f;
        a->gs_kt = 105.0f;
        a->trk_deg = 60.0f;
        a->rotorcraft = true;
    } else { /* KIND_GROUND: taxiing at SOF */
        a->icao = 0x45B2E1;
        snprintf(a->callsign, sizeof(a->callsign), "LZB471");
        snprintf(a->type, sizeof(a->type), "BCS3");
        snprintf(a->reg, sizeof(a->reg), "LZ-FBH");
        a->squawk = 2000;
        a->lat_deg = sof->lat + 0.001f;
        a->lon_deg = sof->lon - 0.012f;
        a->gs_kt = 8.0f;
        a->trk_deg = 89.0f;
        a->on_ground = true;
        set_route(rt, HOME_AIRPORT, 24);
    }
}

void traffic_sim_init(traffic_sim_t *sim, float home_lat, float home_lon, uint32_t seed)
{
    memset(sim, 0, sizeof(*sim));
    sim->seed = seed ? seed : 7u;
    sim->home_lat = home_lat;
    sim->home_lon = home_lon;
    unsigned n = 0;
    for (unsigned i = 0; i < 4; ++i) {
        spawn(sim, n++, KIND_DEP);
    }
    for (unsigned i = 0; i < 4; ++i) {
        spawn(sim, n++, KIND_ARR);
    }
    for (unsigned i = 0; i < 18; ++i) {
        spawn(sim, n++, KIND_OVER);
    }
    spawn(sim, n++, KIND_HELI);
    spawn(sim, n++, KIND_GROUND);
    sim->count = (uint16_t)n;
}

static bool step_one(traffic_sim_t *s, unsigned i, float dt)
{
    traffic_report_t *a = &s->ac[i];
    const traffic_airport_t *sof = &AIRPORTS[HOME_AIRPORT];
    if (!a->on_ground || a->gs_kt > 0.0f) {
        geo_dead_reckon(&a->lat_deg, &a->lon_deg, a->gs_kt, a->trk_deg, dt);
    }
    if (a->on_ground) {
        if (fabsf(a->lon_deg - sof->lon) > 0.03f) {
            a->trk_deg = geo_wrap360(a->trk_deg + 180.0f);
        }
        return false;
    }
    a->alt_ft = fmaxf(0.0f, a->alt_ft + a->vs_fpm * dt / 60.0f);
    if (a->vs_fpm > 0.0f && a->alt_ft > 36000.0f) {
        a->alt_ft = 36000.0f;
        a->vs_fpm = 0.0f;
    }
    if (s->kind[i] == KIND_ARR) {
        /* Steer to the field and descend on a ~3 degree profile. */
        geo_origin_t here;
        geo_origin_init(&here, a->lat_deg, a->lon_deg, 0.0f);
        float rem, want;
        geo_dist_brg(&here, sof->lat, sof->lon, &rem, &want);
        const float dd = fmodf(want - a->trk_deg + 540.0f, 360.0f) - 180.0f;
        const float turn = fmaxf(-3.0f * dt, fminf(3.0f * dt, dd));
        a->trk_deg = geo_wrap360(a->trk_deg + turn);
        const float need = a->alt_ft / fmaxf(rem, 0.5f) * a->gs_kt / 60.0f * 0.9f;
        a->vs_fpm = -fminf(1800.0f, fmaxf(500.0f, need));
        if (rem < 2.0f || a->alt_ft < 1900.0f) {
            return true;
        }
    }
    if (s->kind[i] == KIND_HELI) {
        a->trk_deg = geo_wrap360(a->trk_deg + 1.2f * dt);
    }
    geo_origin_t home;
    geo_origin_init(&home, s->home_lat, s->home_lon, 0.0f);
    float d;
    geo_dist_brg(&home, a->lat_deg, a->lon_deg, &d, NULL);
    return d > RESPAWN_NM;
}

void traffic_sim_step(traffic_sim_t *sim, float dt_s)
{
    for (unsigned i = 0; i < sim->count; ++i) {
        if (step_one(sim, i, dt_s)) {
            spawn(sim, i, sim->kind[i]);
        }
    }
}

void traffic_sim_emit(const traffic_sim_t *sim, traffic_t *table, uint32_t now_ms)
{
    for (unsigned i = 0; i < sim->count; ++i) {
        traffic_ac_t *a = traffic_update(table, &sim->ac[i], now_ms);
        if (a) {
            a->route = sim->route[i];
        }
    }
}

void traffic_sim_emergency(traffic_sim_t *sim)
{
    for (unsigned i = 0; i < sim->count; ++i) {
        if (sim->kind[i] == KIND_DEP) {
            sim->ac[i].squawk = 7700;
            return;
        }
    }
}
