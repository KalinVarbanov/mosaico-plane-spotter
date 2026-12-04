// SPDX-License-Identifier: Apache-2.0
#pragma once

/* Portable decoders and encoders for the web services Plane Spotter uses:
 * adsb.lol / adsb.fi aircraft lists, adsbdb routes, BeaconDB
 * geolocation. C99 + libc, no allocation, no IDF. Inputs need not be
 * NUL-terminated; truncated JSON decodes as far as it is complete. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "app_traffic.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Non-ICAO addresses ("~abc123", TIS-B / anonymous) are kept with this bit set. */
#define CODEC_NON_ICAO_FLAG 0x01000000u

/** Decode an adsb.lol "v2" / adsb.fi "v3" (readsb) aircraft list into
 *  out[0..max). Skipped: aircraft without a position, and emitter category
 *  C* and type "TWR" (ground vehicles, transmitters, obstacles). Returns the number written;
 *  *total (optional) receives the number of aircraft seen in the input.
 *  Returns 0 and *total 0 for input that is not such a document. */
size_t codec_adsb_decode(const char *json, size_t len, traffic_report_t *out, size_t max, size_t *total);

/** Result of an adsbdb callsign lookup. */
typedef enum {
    CODEC_ROUTE_OK = 0,     /**< *route is filled and valid. */
    CODEC_ROUTE_UNKNOWN,    /**< The service has no route for this callsign. */
    CODEC_ROUTE_BAD,        /**< Not an adsbdb document (or truncated). */
} codec_route_result_t;

/** Decode https://api.adsbdb.com/v0/callsign/{cs}. Codes prefer IATA, then
 *  ICAO; names are the municipality (city). */
codec_route_result_t codec_adsbdb_route(const char *json, size_t len, traffic_route_t *route);

/** One observed access point for Wi-Fi positioning. */
typedef struct {
    uint8_t bssid[6];
    int8_t rssi_dbm;
    uint8_t channel;
} codec_ap_t;

/** Build a BeaconDB / Ichnaea /v1/geolocate request body with considerIp so
 *  the service falls back to IP geolocation when the APs are unknown.
 *  Returns the length written (without NUL), or 0 if cap is too small. */
size_t codec_geolocate_request(const codec_ap_t *aps, size_t count, char *out, size_t cap);

/** Geolocation fix decoded from a /v1/geolocate response. */
typedef struct {
    float lat_deg, lon_deg;
    float accuracy_m;
    bool ip_fallback;       /**< "fallback": "ipf": city-level IP position. */
} codec_fix_t;

/** Decode a /v1/geolocate response; false for errors ("not found") or bad input. */
bool codec_geolocate_decode(const char *json, size_t len, codec_fix_t *fix);

/* ---------- traffic sources ----------------------------------------------- */

/** Aircraft list services, in order of preference (same readsb JSON). */
typedef enum { CODEC_SRC_ADSBLOL = 0, CODEC_SRC_ADSBFI, CODEC_SRC_COUNT } codec_src_t;

#define CODEC_POLL_MS 5000u             /* adsb.lol answers 429 to a 2 s cadence */
#define CODEC_BACKOFF_DEFAULT_S 15u     /* when a 429 / 5xx carries no Retry-After */
#define CODEC_BACKOFF_MAX_S 300u

/** Which source to ask next, honouring each one's back-off (Retry-After). */
typedef struct {
    uint32_t until_ms[CODEC_SRC_COUNT]; /* clock time before which a source is not asked */
    bool backing_off[CODEC_SRC_COUNT];
} codec_sources_t;

/** Source to poll at now_ms, or -1 while every source backs off;
 *  *wait_ms (optional) receives the time until one is free again. */
int codec_source_pick(const codec_sources_t *s, uint32_t now_ms, uint32_t *wait_ms);

/** Record a reply: http_status 0 = no reply (network error, timeout).
 *  429 and 5xx back off for retry_after_s (0 = default, capped at
 *  CODEC_BACKOFF_MAX_S); other 4xx (access refused) for 10 minutes;
 *  2xx/3xx clear it. */
void codec_source_result(codec_sources_t *s, codec_src_t src, int http_status, uint32_t retry_after_s,
                         uint32_t now_ms);

/** URL of the aircraft list within range_nm (capped at 250) of lat/lon.
 *  Returns the length, or 0 if cap is too small. */
size_t codec_source_url(codec_src_t src, float lat_deg, float lon_deg, float range_nm, char *out, size_t cap);

/** Short name for logs and Settings ("adsb.lol"). */
const char *codec_source_name(codec_src_t src);

/** Parse a decimal degrees string as typed by a user ("42.6977", " 23,32 ").
 *  False unless the whole string is one number within [-limit, limit]. */
bool codec_parse_degrees(const char *text, float limit, float *out);

#ifdef __cplusplus
}
#endif
