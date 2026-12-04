// SPDX-License-Identifier: Apache-2.0
#include "app_codec.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "codec_json.h"

#define KEY_LEN 24
#define TEXT_LEN 64     /* longest string value we keep (airport names are cut later) */

static void copy_trim(char *dst, size_t cap, const char *src)
{
    while (*src == ' ') {
        ++src;
    }
    size_t n = strlen(src);
    while (n && src[n - 1] == ' ') {
        --n;
    }
    if (n >= cap) {
        n = cap - 1;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static uint32_t parse_hex_address(const char *text)
{
    uint32_t flag = 0;
    if (*text == '~') {
        flag = CODEC_NON_ICAO_FLAG;
        ++text;
    }
    char *stop;
    const unsigned long v = strtoul(text, &stop, 16);
    if (stop == text || *stop != '\0' || v == 0 || v > 0xFFFFFFul) {
        return 0;
    }
    return (uint32_t)v | flag;
}

/* ---------- adsb.lol / adsb.fi (readsb JSON) ------------------------------- */

/* One aircraft object; j is positioned after its '{'. Returns true when the
 * object closed cleanly and carried a usable address and position. */
static bool decode_aircraft(js_t *j, traffic_report_t *r)
{
    char key[KEY_LEN], text[TEXT_LEN];
    bool have_lat = false, have_lon = false, have_rate = false, surface = false;
    memset(r, 0, sizeof(*r));
    while (js_next_key(j, key, sizeof(key))) {
        if (!strcmp(key, "hex")) {
            r->icao = js_string(j, text, sizeof(text)) ? parse_hex_address(text) : 0;
        } else if (!strcmp(key, "flight")) {
            if (js_string(j, text, sizeof(text))) {
                copy_trim(r->callsign, sizeof(r->callsign), text);
            }
        } else if (!strcmp(key, "t")) {
            if (js_string(j, text, sizeof(text))) {
                copy_trim(r->type, sizeof(r->type), text);
            }
        } else if (!strcmp(key, "r")) {
            if (js_string(j, text, sizeof(text))) {
                copy_trim(r->reg, sizeof(r->reg), text);
            }
        } else if (!strcmp(key, "alt_baro")) {
            if (js_peek(j) == JS_STRING) {
                r->on_ground = js_string(j, text, sizeof(text)) && !strcmp(text, "ground");
            } else {
                r->alt_ft = (float)js_number_or(j, 0.0, NULL);
            }
        } else if (!strcmp(key, "gs")) {
            r->gs_kt = (float)js_number_or(j, 0.0, NULL);
        } else if (!strcmp(key, "track")) {
            r->trk_deg = (float)js_number_or(j, 0.0, NULL);
        } else if (!strcmp(key, "baro_rate")) {
            bool ok;
            const float v = (float)js_number_or(j, 0.0, &ok);
            if (ok) {
                r->vs_fpm = v;      /* preferred over geom_rate */
                have_rate = true;
            }
        } else if (!strcmp(key, "geom_rate")) {
            const float v = (float)js_number_or(j, 0.0, NULL);
            if (!have_rate) {
                r->vs_fpm = v;
            }
        } else if (!strcmp(key, "squawk")) {
            if (js_string(j, text, sizeof(text))) {
                r->squawk = (uint16_t)strtoul(text, NULL, 10);
            }
        } else if (!strcmp(key, "category")) {
            if (js_string(j, text, sizeof(text))) {
                r->rotorcraft = !strcmp(text, "A7");
                surface = text[0] == 'C';   /* C0-C7: vehicles, towers, obstacles */
            }
        } else if (!strcmp(key, "lat")) {
            r->lat_deg = (float)js_number_or(j, 0.0, &have_lat);
        } else if (!strcmp(key, "lon")) {
            r->lon_deg = (float)js_number_or(j, 0.0, &have_lon);
        } else if (!strcmp(key, "seen_pos")) {
            r->age_s = (float)js_number_or(j, 0.0, NULL);
        } else {
            (void)js_skip(j);
        }
    }
    if (j->err) {
        return false;
    }
    if (r->trk_deg < 0.0f || r->trk_deg >= 360.0f) {
        r->trk_deg = fmodf(fmodf(r->trk_deg, 360.0f) + 360.0f, 360.0f);
    }
    if (r->age_s < 0.0f || r->age_s > 60.0f) {
        r->age_s = 0.0f;
    }
    /* Ground transmitters carry type "TWR", often without a category. */
    surface = surface || !strcmp(r->type, "TWR");
    return r->icao && have_lat && have_lon && !surface;
}

size_t codec_adsb_decode(const char *json, size_t len, traffic_report_t *out, size_t max, size_t *total)
{
    js_t j;
    char key[KEY_LEN];
    size_t n = 0, seen = 0;
    js_init(&j, json, len);
    if (js_enter(&j, '{')) {
        while (js_next_key(&j, key, sizeof(key))) {
            /* adsb.lol and adsb.fi v3: "ac"; older readsb: "aircraft". */
            if ((strcmp(key, "ac") && strcmp(key, "aircraft")) || js_peek(&j) != JS_ARRAY) {
                (void)js_skip(&j);
                continue;
            }
            (void)js_enter(&j, '[');
            while (js_next_item(&j)) {
                if (js_peek(&j) != JS_OBJECT) {
                    (void)js_skip(&j);
                    continue;
                }
                (void)js_enter(&j, '{');
                traffic_report_t r;
                const bool ok = decode_aircraft(&j, &r);
                if (j.err) {
                    break;      /* truncated: keep what was complete */
                }
                ++seen;
                if (ok && n < max) {
                    out[n++] = r;
                }
            }
        }
    }
    if (total) {
        *total = seen;
    }
    return n;
}

/* ---------- adsbdb routes ------------------------------------------------- */

typedef struct {
    char iata[8], icao[8], city[TEXT_LEN];
    double lat, lon;
    bool have_lat, have_lon;
} airport_t;

static bool decode_airport(js_t *j, airport_t *a)
{
    char key[KEY_LEN];
    memset(a, 0, sizeof(*a));
    if (!js_enter(j, '{')) {
        return false;
    }
    while (js_next_key(j, key, sizeof(key))) {
        if (!strcmp(key, "iata_code") && js_peek(j) == JS_STRING) {
            (void)js_string(j, a->iata, sizeof(a->iata));
        } else if (!strcmp(key, "icao_code") && js_peek(j) == JS_STRING) {
            (void)js_string(j, a->icao, sizeof(a->icao));
        } else if (!strcmp(key, "municipality") && js_peek(j) == JS_STRING) {
            (void)js_string(j, a->city, sizeof(a->city));
        } else if (!strcmp(key, "latitude")) {
            bool ok;
            a->lat = js_number_or(j, 0.0, &ok);
            a->have_lat = ok;
        } else if (!strcmp(key, "longitude")) {
            bool ok;
            a->lon = js_number_or(j, 0.0, &ok);
            a->have_lon = ok;
        } else {
            (void)js_skip(j);
        }
    }
    return !j->err && a->have_lat && a->have_lon && (a->iata[0] || a->icao[0]);
}

/* Cut a UTF-8 city name to cap bytes without splitting a character. */
static void copy_utf8(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
        while (n && ((unsigned char)src[n] & 0xC0) == 0x80) {
            --n;    /* src[n] is a continuation byte: back off to a lead byte */
        }
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void fill_end(const airport_t *a, char *code, char *name, float *lat, float *lon)
{
    const char *src = (a->iata[0] && strlen(a->iata) < TRAFFIC_CODE_LEN) ? a->iata : a->icao;
    const size_t n = strnlen(src, TRAFFIC_CODE_LEN - 1);
    memcpy(code, src, n);
    code[n] = '\0';
    copy_utf8(name, TRAFFIC_PLACE_LEN, a->city);
    *lat = (float)a->lat;
    *lon = (float)a->lon;
}

codec_route_result_t codec_adsbdb_route(const char *json, size_t len, traffic_route_t *route)
{
    js_t j;
    char key[KEY_LEN];
    airport_t from, to;
    bool have_from = false, have_to = false, response_seen = false, unknown = false;
    memset(route, 0, sizeof(*route));
    js_init(&j, json, len);
    if (!js_enter(&j, '{')) {
        return CODEC_ROUTE_BAD;
    }
    while (js_next_key(&j, key, sizeof(key))) {
        if (strcmp(key, "response")) {
            (void)js_skip(&j);
            continue;
        }
        response_seen = true;
        if (js_peek(&j) != JS_OBJECT) {
            unknown = true;             /* "unknown callsign" */
            (void)js_skip(&j);
            continue;
        }
        (void)js_enter(&j, '{');
        while (js_next_key(&j, key, sizeof(key))) {
            if (strcmp(key, "flightroute") || js_peek(&j) != JS_OBJECT) {
                (void)js_skip(&j);
                continue;
            }
            (void)js_enter(&j, '{');
            while (js_next_key(&j, key, sizeof(key))) {
                if (!strcmp(key, "origin") && js_peek(&j) == JS_OBJECT) {
                    have_from = decode_airport(&j, &from);
                } else if (!strcmp(key, "destination") && js_peek(&j) == JS_OBJECT) {
                    have_to = decode_airport(&j, &to);
                } else {
                    (void)js_skip(&j);
                }
            }
        }
    }
    if (j.err && !(have_from && have_to)) {
        return CODEC_ROUTE_BAD;
    }
    if (have_from && have_to) {
        fill_end(&from, route->from, route->from_name, &route->from_lat, &route->from_lon);
        fill_end(&to, route->to, route->to_name, &route->to_lat, &route->to_lon);
        route->valid = true;
        return CODEC_ROUTE_OK;
    }
    return (response_seen || unknown) ? CODEC_ROUTE_UNKNOWN : CODEC_ROUTE_BAD;
}

/* ---------- BeaconDB / Ichnaea geolocation ---------------------------------- */

size_t codec_geolocate_request(const codec_ap_t *aps, size_t count, char *out, size_t cap)
{
    size_t n = 0;
    int w = snprintf(out, cap, "{\"considerIp\":true,\"wifiAccessPoints\":[");
    if (w < 0 || (size_t)w >= cap) {
        return 0;
    }
    n = (size_t)w;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *b = aps[i].bssid;
        w = snprintf(out + n, cap - n,
                     "%s{\"macAddress\":\"%02x:%02x:%02x:%02x:%02x:%02x\",\"signalStrength\":%d,\"channel\":%u}",
                     i ? "," : "", b[0], b[1], b[2], b[3], b[4], b[5], aps[i].rssi_dbm, aps[i].channel);
        if (w < 0 || (size_t)w >= cap - n) {
            return 0;
        }
        n += (size_t)w;
    }
    w = snprintf(out + n, cap - n, "]}");
    if (w < 0 || (size_t)w >= cap - n) {
        return 0;
    }
    return n + (size_t)w;
}

bool codec_geolocate_decode(const char *json, size_t len, codec_fix_t *fix)
{
    js_t j;
    char key[KEY_LEN], text[16];
    bool have_lat = false, have_lon = false, error = false;
    memset(fix, 0, sizeof(*fix));
    js_init(&j, json, len);
    if (!js_enter(&j, '{')) {
        return false;
    }
    while (js_next_key(&j, key, sizeof(key))) {
        if (!strcmp(key, "location") && js_peek(&j) == JS_OBJECT) {
            (void)js_enter(&j, '{');
            while (js_next_key(&j, key, sizeof(key))) {
                if (!strcmp(key, "lat")) {
                    fix->lat_deg = (float)js_number_or(&j, 0.0, &have_lat);
                } else if (!strcmp(key, "lng")) {
                    fix->lon_deg = (float)js_number_or(&j, 0.0, &have_lon);
                } else {
                    (void)js_skip(&j);
                }
            }
        } else if (!strcmp(key, "accuracy")) {
            fix->accuracy_m = (float)js_number_or(&j, 0.0, NULL);
        } else if (!strcmp(key, "fallback") && js_peek(&j) == JS_STRING) {
            fix->ip_fallback = js_string(&j, text, sizeof(text)) && !strcmp(text, "ipf");
        } else if (!strcmp(key, "error")) {
            error = true;
            (void)js_skip(&j);
        } else {
            (void)js_skip(&j);
        }
    }
    return !j.err && !error && have_lat && have_lon && fabsf(fix->lat_deg) <= 90.0f &&
           fabsf(fix->lon_deg) <= 180.0f && !(fix->lat_deg == 0.0f && fix->lon_deg == 0.0f);
}

bool codec_parse_degrees(const char *text, float limit, float *out)
{
    char tmp[24];
    size_t n = 0;
    if (!text) {
        return false;
    }
    while (*text == ' ') {
        ++text;
    }
    for (; *text && n + 1 < sizeof(tmp); ++text) {
        tmp[n++] = *text == ',' ? '.' : *text;  /* accept a decimal comma */
    }
    while (n && tmp[n - 1] == ' ') {
        --n;
    }
    tmp[n] = '\0';
    if (!n || *text) {
        return false;
    }
    char *stop;
    const double v = strtod(tmp, &stop);
    if (*stop != '\0' || !(fabs(v) <= limit)) {
        return false;
    }
    *out = (float)v;
    return true;
}
