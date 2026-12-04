// SPDX-License-Identifier: Apache-2.0
/* Host test for app_codec. From the project folder:
 *   gcc -O2 -Wall -Wextra -Icomponents/app_geo/include -Icomponents/app_traffic/include \
 *       -Icomponents/app_codec/include components/app_geo/app_geo.c \
 *       components/app_traffic/app_traffic.c components/app_codec/app_codec.c \
 *       components/app_codec/codec_json.c components/app_codec/codec_source.c \
 *       components/app_codec/test/test_app_codec.c \
 *       -lm -o build-test/test_app_codec.exe
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app_codec.h"

static int failures;

static void check(const char *what, int ok)
{
    printf("%-4s %s\n", ok ? "ok" : "FAIL", what);
    failures += !ok;
}

/* Shape of an adsb.lol v2 response (fields as served by readsb). */
static const char ADSB[] =
    "{\"ac\":[\n"
    " {\"hex\":\"4ca7b5\",\"type\":\"adsb_icao\",\"flight\":\"RYR12AB \",\"r\":\"EI-DCL\",\"t\":\"B738\","
    "  \"alt_baro\":35000,\"alt_geom\":35650,\"gs\":452.3,\"track\":127.4,\"baro_rate\":-64,"
    "  \"geom_rate\":-32,\"squawk\":\"2245\",\"emergency\":\"none\",\"category\":\"A3\","
    "  \"nav_qnh\":1013.6,\"nav_modes\":[\"autopilot\",\"vnav\"],\"lat\":42.81234,\"lon\":23.10012,"
    "  \"nic\":8,\"seen_pos\":0.4,\"seen\":0.1,\"rssi\":-21.5,\"dst\":7.2,\"dir\":312.1},\n"
    " {\"hex\":\"~2a1f00\",\"type\":\"tisb_other\",\"alt_baro\":\"ground\",\"gs\":12,\"lat\":42.69,\"lon\":23.41},\n"
    " {\"hex\":\"457100\",\"flight\":\"LZHAB   \",\"category\":\"A7\",\"alt_baro\":1500,\"geom_rate\":512,"
    "  \"squawk\":\"7700\",\"lat\":42.7,\"lon\":23.3,\"track\":-10},\n"
    " {\"hex\":\"457101\",\"flight\":\"NOPOS\",\"alt_baro\":12000,\"seen\":3.2},\n"
    " {\"hex\":\"45\\u0037102\",\"flight\":\"ESC\\\"AP\",\"lat\":1,\"lon\":2},\n"
    " {\"hex\":\"456046\",\"flight\":\"TXLU08  \",\"r\":\"TWR\",\"t\":\"TWR\",\"alt_baro\":\"ground\","
    "  \"category\":\"C0\",\"lat\":42.57,\"lon\":22.97},\n"
    " {\"hex\":\"456004\",\"r\":\"TWR\",\"t\":\"TWR\",\"alt_baro\":\"ground\",\"lat\":42.92,\"lon\":23.14}\n"
    "],\"msg\":\"No error\",\"now\":1764766800123,\"total\":5,\"ctime\":1764766800123,\"ptime\":3}";

static const char ROUTE[] =
    "{\"response\":{\"flightroute\":{\"callsign\":\"WZZ4321\",\"callsign_icao\":\"WZZ4321\","
    "\"airline\":{\"name\":\"Wizz Air\",\"icao\":\"WZZ\",\"iata\":\"W6\",\"country\":\"Hungary\"},"
    "\"origin\":{\"country_iso_name\":\"BG\",\"country_name\":\"Bulgaria\",\"elevation\":1742,"
    "\"iata_code\":\"SOF\",\"icao_code\":\"LBSF\",\"latitude\":42.696693,\"longitude\":23.411436,"
    "\"municipality\":\"Sofia\",\"name\":\"Sofia Airport\"},"
    "\"destination\":{\"iata_code\":\"\",\"icao_code\":\"EDDB\",\"latitude\":52.351389,"
    "\"longitude\":13.493889,\"municipality\":\"Sch\\u00f6nefeld bei Berlin-Brandenburg\",\"name\":\"BER\"}}}}";

int main(void)
{
    traffic_report_t r[8];
    size_t total = 0;
    size_t n = codec_adsb_decode(ADSB, sizeof(ADSB) - 1, r, 8, &total);
    check("adsb: 6 seen, 4 with position and not on the ground list", total == 7 && n == 4);
    check("adsb: address and callsign trimmed", r[0].icao == 0x4CA7B5 && !strcmp(r[0].callsign, "RYR12AB"));
    check("adsb: type and registration", !strcmp(r[0].type, "B738") && !strcmp(r[0].reg, "EI-DCL"));
    check("adsb: altitude, speed, track", r[0].alt_ft == 35000.0f && fabsf(r[0].gs_kt - 452.3f) < 0.01f &&
          fabsf(r[0].trk_deg - 127.4f) < 0.01f);
    check("adsb: baro_rate preferred over geom_rate", r[0].vs_fpm == -64.0f);
    check("adsb: squawk and position age", r[0].squawk == 2245 && fabsf(r[0].age_s - 0.4f) < 0.001f &&
          fabsf(r[0].lat_deg - 42.81234f) < 1e-5f);
    check("adsb: non-ICAO address flagged, on ground",
          r[1].icao == (0x2A1F00u | CODEC_NON_ICAO_FLAG) && r[1].on_ground);
    check("adsb: rotorcraft, geom_rate fallback, emergency",
          r[2].rotorcraft && r[2].vs_fpm == 512.0f && traffic_is_emergency(&r[2]));
    check("adsb: negative track normalised", fabsf(r[2].trk_deg - 350.0f) < 0.01f);
    check("adsb: escapes decoded", r[3].icao == 0x457102 && !strcmp(r[3].callsign, "ESC\"AP"));

    n = codec_adsb_decode(ADSB, sizeof(ADSB) - 1, r, 2, &total);
    check("adsb: output capped at max", n == 2 && total == 7);
    /* Truncated in the middle of the third aircraft: the first two survive. */
    const char *cut = strstr(ADSB, "\"category\":\"A7\"");
    n = codec_adsb_decode(ADSB, (size_t)(cut - ADSB), r, 8, &total);
    check("adsb: truncated input keeps complete aircraft", n == 2 && total == 2);
    check("adsb: empty list", codec_adsb_decode("{\"ac\":[],\"now\":1}", 17, r, 8, &total) == 0 && total == 0);
    check("adsb: null list", codec_adsb_decode("{\"ac\":null,\"now\":1}", 19, r, 8, &total) == 0);
    check("adsb: garbage", codec_adsb_decode("<html>502</html>", 16, r, 8, &total) == 0 && total == 0);

    traffic_route_t route;
    check("route: decoded", codec_adsbdb_route(ROUTE, sizeof(ROUTE) - 1, &route) == CODEC_ROUTE_OK && route.valid);
    check("route: IATA code, else ICAO", !strcmp(route.from, "SOF") && !strcmp(route.to, "EDDB"));
    check("route: city names cut to the field", !strcmp(route.from_name, "Sofia") &&
          strlen(route.to_name) == TRAFFIC_PLACE_LEN - 1);
    check("route: coordinates", fabsf(route.from_lat - 42.6967f) < 1e-3f && fabsf(route.to_lon - 13.4939f) < 1e-3f);
    const char unknown[] = "{\"response\":\"unknown callsign\"}";
    check("route: unknown callsign", codec_adsbdb_route(unknown, sizeof(unknown) - 1, &route) == CODEC_ROUTE_UNKNOWN &&
          !route.valid);
    check("route: bad input", codec_adsbdb_route("Too Many", 8, &route) == CODEC_ROUTE_BAD);

    const codec_ap_t aps[2] = {{{0x01, 0x23, 0x45, 0x67, 0x89, 0xab}, -61, 6}, {{0xa0, 0, 0, 0, 0, 0xff}, -80, 11}};
    char body[256];
    size_t len = codec_geolocate_request(aps, 2, body, sizeof(body));
    check("geolocate: request body",
          len == strlen(body) && !strcmp(body, "{\"considerIp\":true,\"wifiAccessPoints\":["
          "{\"macAddress\":\"01:23:45:67:89:ab\",\"signalStrength\":-61,\"channel\":6},"
          "{\"macAddress\":\"a0:00:00:00:00:ff\",\"signalStrength\":-80,\"channel\":11}]}"));
    check("geolocate: request without APs", codec_geolocate_request(aps, 0, body, sizeof(body)) > 0 &&
          !strcmp(body, "{\"considerIp\":true,\"wifiAccessPoints\":[]}"));
    check("geolocate: small buffer", codec_geolocate_request(aps, 2, body, 60) == 0);

    codec_fix_t fix;
    const char ok[] = "{\"location\": {\"lat\": 42.6971, \"lng\": 23.3233}, \"accuracy\": 38.0}";
    check("geolocate: Wi-Fi fix", codec_geolocate_decode(ok, sizeof(ok) - 1, &fix) && !fix.ip_fallback &&
          fabsf(fix.lat_deg - 42.6971f) < 1e-4f && fix.accuracy_m == 38.0f);
    const char ip[] = "{\"location\":{\"lat\":42.7,\"lng\":23.3},\"accuracy\":25000,\"fallback\":\"ipf\"}";
    check("geolocate: IP fallback", codec_geolocate_decode(ip, sizeof(ip) - 1, &fix) && fix.ip_fallback);
    const char nf[] = "{\"error\":{\"errors\":[{\"domain\":\"geolocation\",\"reason\":\"notFound\"}],\"code\":404}}";
    check("geolocate: not found", !codec_geolocate_decode(nf, sizeof(nf) - 1, &fix));

    codec_sources_t src = {0};
    uint32_t wait;
    check("sources: adsb.lol first", codec_source_pick(&src, 1000, &wait) == CODEC_SRC_ADSBLOL && wait == 0);
    codec_source_result(&src, CODEC_SRC_ADSBLOL, 429, 11, 1000);
    check("sources: 429 switches to adsb.fi", codec_source_pick(&src, 2000, NULL) == CODEC_SRC_ADSBFI);
    codec_source_result(&src, CODEC_SRC_ADSBFI, 503, 0, 2000);
    check("sources: both backing off, wait for the sooner",
          codec_source_pick(&src, 3000, &wait) == -1 && wait == 9000);
    check("sources: adsb.lol again after Retry-After", codec_source_pick(&src, 12000, NULL) == CODEC_SRC_ADSBLOL);
    codec_source_result(&src, CODEC_SRC_ADSBLOL, 200, 0, 12000);
    check("sources: success clears back-off", !src.backing_off[CODEC_SRC_ADSBLOL]);
    codec_source_result(&src, CODEC_SRC_ADSBLOL, 429, 100000, 12000);
    check("sources: Retry-After capped", src.until_ms[CODEC_SRC_ADSBLOL] == 12000 + CODEC_BACKOFF_MAX_S * 1000);
    codec_source_result(&src, CODEC_SRC_ADSBFI, 403, 0, 12000);
    check("sources: 403 backs off for 10 minutes", src.until_ms[CODEC_SRC_ADSBFI] == 12000 + 600000);
    char url[128];
    check("sources: adsb.lol URL", codec_source_url(CODEC_SRC_ADSBLOL, 42.6977f, 23.3219f, 25, url, sizeof(url)) &&
          !strcmp(url, "https://api.adsb.lol/v2/lat/42.6977/lon/23.3219/dist/25"));
    check("sources: adsb.fi URL, range capped",
          codec_source_url(CODEC_SRC_ADSBFI, -33.9f, 151.2f, 400, url, sizeof(url)) &&
          !strcmp(url, "https://opendata.adsb.fi/api/v3/lat/-33.9000/lon/151.2000/dist/250"));

    float v;
    check("degrees: plain", codec_parse_degrees("42.6977", 90, &v) && fabsf(v - 42.6977f) < 1e-5f);
    check("degrees: comma, spaces, sign", codec_parse_degrees(" -23,5 ", 180, &v) && v == -23.5f);
    check("degrees: rejects junk and range", !codec_parse_degrees("42N", 90, &v) &&
          !codec_parse_degrees("95", 90, &v) && !codec_parse_degrees("", 90, &v) && !codec_parse_degrees("nan", 90, &v));

    printf("%s (%d failure%s)\n", failures ? "FAILED" : "ALL OK", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
