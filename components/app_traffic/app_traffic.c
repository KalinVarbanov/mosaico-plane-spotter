// SPDX-License-Identifier: Apache-2.0
#include "app_traffic.h"

#include <stdlib.h>
#include <string.h>

void traffic_init(traffic_t *t)
{
    memset(t, 0, sizeof(*t));
}

traffic_ac_t *traffic_find(traffic_t *t, uint32_t icao)
{
    if (!icao) {
        return NULL;
    }
    for (unsigned i = 0; i < TRAFFIC_MAX; ++i) {
        if (t->ac[i].used && t->ac[i].r.icao == icao) {
            return &t->ac[i];
        }
    }
    return NULL;
}

static void trail_push(traffic_ac_t *a)
{
    const unsigned idx = (a->trail_head + a->trail_count) % TRAFFIC_TRAIL_LEN;
    a->trail[idx][0] = a->r.lat_deg;
    a->trail[idx][1] = a->r.lon_deg;
    if (a->trail_count < TRAFFIC_TRAIL_LEN) {
        ++a->trail_count;
    } else {
        a->trail_head = (uint8_t)((a->trail_head + 1) % TRAFFIC_TRAIL_LEN);
    }
}

traffic_ac_t *traffic_update(traffic_t *t, const traffic_report_t *rep, uint32_t now_ms)
{
    if (!rep->icao || rep->lat_deg < -90.0f || rep->lat_deg > 90.0f ||
        rep->lon_deg < -180.0f || rep->lon_deg > 180.0f) {
        return NULL;
    }
    traffic_ac_t *a = traffic_find(t, rep->icao);
    if (!a) {
        for (unsigned i = 0; i < TRAFFIC_MAX && !a; ++i) {
            if (!t->ac[i].used) {
                a = &t->ac[i];
            }
        }
        if (!a) {
            ++t->dropped;
            return NULL;
        }
        memset(a, 0, sizeof(*a));
        a->used = true;
        ++t->count;
    } else if (strcmp(a->r.callsign, rep->callsign) != 0) {
        a->route.valid = false;     /* new flight number: the old route no longer applies */
    }
    a->r = *rep;
    if (a->r.on_ground) {
        a->r.alt_ft = 0.0f;
    }
    /* Bring the measured position to "now" so it matches dead-reckoned peers. */
    if (rep->age_s > 0.0f && !rep->on_ground) {
        geo_dead_reckon(&a->r.lat_deg, &a->r.lon_deg, rep->gs_kt, rep->trk_deg, rep->age_s);
    }
    a->r.age_s = 0.0f;
    a->last_ms = now_ms;
    if (a->trail_count == 0) {
        trail_push(a);
    }
    return a;
}

void traffic_advance(traffic_t *t, float dt_s)
{
    for (unsigned i = 0; i < TRAFFIC_MAX; ++i) {
        traffic_ac_t *a = &t->ac[i];
        if (!a->used) {
            continue;
        }
        if (!a->r.on_ground || a->r.gs_kt > 1.0f) {
            geo_dead_reckon(&a->r.lat_deg, &a->r.lon_deg, a->r.gs_kt, a->r.trk_deg, dt_s);
        }
        if (!a->r.on_ground) {
            a->r.alt_ft += a->r.vs_fpm * dt_s / 60.0f;
            if (a->r.alt_ft < 0.0f) {
                a->r.alt_ft = 0.0f;
            }
        }
        a->trail_timer_s += dt_s;
        if (a->trail_timer_s >= TRAFFIC_TRAIL_PERIOD_S) {
            a->trail_timer_s = 0.0f;
            trail_push(a);
        }
    }
}

unsigned traffic_expire(traffic_t *t, uint32_t now_ms, uint32_t timeout_ms)
{
    unsigned removed = 0;
    for (unsigned i = 0; i < TRAFFIC_MAX; ++i) {
        traffic_ac_t *a = &t->ac[i];
        /* Unsigned subtraction handles clock wrap-around. */
        if (a->used && (uint32_t)(now_ms - a->last_ms) > timeout_ms) {
            a->used = false;
            --t->count;
            ++removed;
        }
    }
    return removed;
}

bool traffic_is_emergency(const traffic_report_t *r)
{
    return r->squawk == 7500 || r->squawk == 7600 || r->squawk == 7700;
}

static int cmp_dist(const void *x, const void *y)
{
    const float a = ((const traffic_sort_item_t *)x)->d, b = ((const traffic_sort_item_t *)y)->d;
    return (a > b) - (a < b);
}

size_t traffic_by_distance(traffic_t *t, const geo_origin_t *origin,
                           const traffic_ac_t **out, size_t max)
{
    traffic_sort_item_t *items = t->sort_scratch;
    size_t n = 0;
    for (unsigned i = 0; i < TRAFFIC_MAX; ++i) {
        if (t->ac[i].used) {
            geo_dist_brg(origin, t->ac[i].r.lat_deg, t->ac[i].r.lon_deg, &items[n].d, NULL);
            items[n].a = &t->ac[i];
            ++n;
        }
    }
    qsort(items, n, sizeof(items[0]), cmp_dist);
    const size_t m = n < max ? n : max;
    for (size_t i = 0; i < m; ++i) {
        out[i] = items[i].a;
    }
    return m;
}

bool traffic_route_plausible(const traffic_route_t *route, float lat_deg, float lon_deg)
{
    if (!route->valid) {
        return false;
    }
    const float direct = geo_gc_nm(route->from_lat, route->from_lon, route->to_lat, route->to_lon);
    const float via = geo_gc_nm(route->from_lat, route->from_lon, lat_deg, lon_deg) +
                      geo_gc_nm(lat_deg, lon_deg, route->to_lat, route->to_lon);
    return via <= direct * 1.25f + 60.0f;
}

bool traffic_route_progress(const traffic_ac_t *ac, float *progress, float *flown_nm, float *left_nm)
{
    if (!ac->route.valid) {
        return false;
    }
    const float d1 = geo_gc_nm(ac->route.from_lat, ac->route.from_lon, ac->r.lat_deg, ac->r.lon_deg);
    const float d2 = geo_gc_nm(ac->r.lat_deg, ac->r.lon_deg, ac->route.to_lat, ac->route.to_lon);
    const float sum = d1 + d2;
    *progress = sum > 0.01f ? d1 / sum : 0.0f;
    if (flown_nm) {
        *flown_nm = d1;
    }
    if (left_nm) {
        *left_nm = d2;
    }
    return true;
}

/* ---------- names --------------------------------------------------------- */

typedef struct {
    const char *code;
    const char *name;
} name_entry_t;

static const name_entry_t AIRLINES[] = {
    {"WZZ", "Wizz Air"}, {"WMT", "Wizz Air Malta"}, {"LZB", "Bulgaria Air"}, {"RYR", "Ryanair"},
    {"THY", "Turkish Airlines"}, {"PGT", "Pegasus"}, {"DLH", "Lufthansa"}, {"AFR", "Air France"},
    {"AUA", "Austrian"}, {"LOT", "LOT Polish"}, {"BAW", "British Airways"}, {"TRA", "Transavia"},
    {"ITY", "ITA Airways"}, {"UAE", "Emirates"}, {"QTR", "Qatar Airways"}, {"ELY", "El Al"},
    {"UPS", "UPS Airlines"}, {"EZY", "easyJet"}, {"KLM", "KLM"}, {"SWR", "Swiss"},
    {"AEE", "Aegean"}, {"ROT", "TAROM"}, {"ASL", "Air Serbia"}, {"FDB", "flydubai"},
    {"ETD", "Etihad"}, {"SVA", "Saudia"}, {"MSR", "EgyptAir"}, {"EWG", "Eurowings"},
    {"VLG", "Vueling"}, {"SXS", "SunExpress"}, {"FDX", "FedEx"}, {"DHK", "DHL"},
};

static const name_entry_t TYPES[] = {
    {"A319", "Airbus A319"}, {"A320", "Airbus A320"}, {"A321", "Airbus A321"},
    {"A20N", "Airbus A320neo"}, {"A21N", "Airbus A321neo"}, {"A332", "Airbus A330-200"},
    {"A333", "Airbus A330-300"}, {"A359", "Airbus A350-900"}, {"A388", "Airbus A380"},
    {"B737", "Boeing 737-700"}, {"B738", "Boeing 737-800"}, {"B38M", "Boeing 737 MAX 8"},
    {"B39M", "Boeing 737 MAX 9"}, {"B763", "Boeing 767-300"}, {"B772", "Boeing 777-200"},
    {"B77W", "Boeing 777-300ER"}, {"B788", "Boeing 787-8"}, {"B789", "Boeing 787-9"},
    {"BCS1", "Airbus A220-100"}, {"BCS3", "Airbus A220-300"}, {"E190", "Embraer 190"},
    {"E195", "Embraer 195"}, {"AT76", "ATR 72-600"}, {"DH8D", "Dash 8-400"},
    {"C172", "Cessna 172"}, {"EC35", "Airbus H135"}, {"AW39", "Leonardo AW139"},
    {"A318", "Airbus A318"}, {"A339", "Airbus A330-900"}, {"A35K", "Airbus A350-1000"},
    {"B739", "Boeing 737-900"}, {"B3XM", "Boeing 737 MAX 10"}, {"B752", "Boeing 757-200"},
    {"B744", "Boeing 747-400"}, {"B748", "Boeing 747-8"}, {"B77L", "Boeing 777-200LR"},
    {"B78X", "Boeing 787-10"}, {"E170", "Embraer 170"}, {"E75L", "Embraer 175"},
    {"E290", "Embraer E190-E2"}, {"E295", "Embraer E195-E2"}, {"CRJ9", "Bombardier CRJ900"},
    {"AT72", "ATR 72"}, {"A400", "Airbus A400M"}, {"C130", "Lockheed C-130 Hercules"},
};

static const char *lookup(const name_entry_t *table, size_t n, const char *key, size_t key_len)
{
    for (size_t i = 0; i < n; ++i) {
        if (strncmp(table[i].code, key, key_len) == 0 && table[i].code[key_len] == '\0') {
            return table[i].name;
        }
    }
    return NULL;
}

const char *traffic_airline_name(const char *callsign)
{
    /* ICAO airline callsigns: three letters, then the flight number. */
    if (!callsign || strlen(callsign) < 4) {
        return NULL;
    }
    for (int i = 0; i < 3; ++i) {
        if (callsign[i] < 'A' || callsign[i] > 'Z') {
            return NULL;
        }
    }
    if (callsign[3] < '0' || callsign[3] > '9') {
        return NULL;
    }
    return lookup(AIRLINES, sizeof(AIRLINES) / sizeof(AIRLINES[0]), callsign, 3);
}

const char *traffic_type_name(const char *type)
{
    if (!type || !type[0]) {
        return NULL;
    }
    return lookup(TYPES, sizeof(TYPES) / sizeof(TYPES[0]), type, strlen(type));
}
