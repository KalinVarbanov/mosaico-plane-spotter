// SPDX-License-Identifier: Apache-2.0
#include "app_locate.h"

#include <stdio.h>
#include <string.h>

#include "app_codec.h"
#include "app_net.h"
#include "esp_check.h"
#include "esp_log.h"
#include "mosaico_shared.h"
#include "nvs.h"

static const char *TAG = "app_locate";

#define GEOLOCATE_URL "https://api.beacondb.net/v1/geolocate"
#define HTTP_TIMEOUT_MS 10000
#define APS_MAX 20              /* BeaconDB needs two or more; more improve the fix */
#define NVS_NAMESPACE "ps_locate"
#define NVS_KEY "fix"
#define CACHE_FORMAT 1u
#define SHARED_VALUE_LEN 24

/* Stored layout; bump CACHE_FORMAT when it changes. */
typedef struct {
    uint32_t format;
    float lat_deg, lon_deg, accuracy_m;
    uint8_t source;
    uint8_t bssid[6];
} stored_fix_t;

/* Scan results: instance-owned, reused (only the feed task locates). */
static codec_ap_t s_aps[APS_MAX];
static app_net_ap_t s_scan[APS_MAX];

static bool shared_degrees(const char *key, float limit, float *out)
{
    char text[SHARED_VALUE_LEN];
    const esp_err_t err = mosaico_shared_get(key, text, sizeof(text));
    const bool ok = err == ESP_OK && codec_parse_degrees(text, limit, out);
    if (err == ESP_OK && !ok) {
        ESP_LOGW(TAG, "shared %s is not decimal degrees; ignored", key);
    }
    return ok;
}

bool app_locate_shared(app_locate_fix_t *out)
{
    float lat, lon;
    if (!shared_degrees("home_lat", 90.0f, &lat) || !shared_degrees("home_lon", 180.0f, &lon)) {
        return false;
    }
    *out = (app_locate_fix_t) {.lat_deg = lat, .lon_deg = lon, .accuracy_m = 0.0f, .source = APP_LOCATE_SHARED};
    return true;
}

bool app_locate_cached(app_locate_fix_t *out, uint8_t bssid[6])
{
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return false;
    }
    stored_fix_t s;
    size_t size = sizeof(s);
    const esp_err_t err = nvs_get_blob(nvs, NVS_KEY, &s, &size);
    nvs_close(nvs);
    if (err != ESP_OK || size != sizeof(s) || s.format != CACHE_FORMAT || !(s.lat_deg >= -90.0f && s.lat_deg <= 90.0f) ||
        !(s.lon_deg >= -180.0f && s.lon_deg <= 180.0f)) {
        return false;
    }
    *out = (app_locate_fix_t) {.lat_deg = s.lat_deg, .lon_deg = s.lon_deg, .accuracy_m = s.accuracy_m,
                               .source = APP_LOCATE_CACHED};
    memcpy(bssid, s.bssid, 6);
    return true;
}

esp_err_t app_locate_save(const app_locate_fix_t *fix, const uint8_t bssid[6])
{
    const stored_fix_t s = {
        .format = CACHE_FORMAT, .lat_deg = fix->lat_deg, .lon_deg = fix->lon_deg, .accuracy_m = fix->accuracy_m,
        .source = (uint8_t)fix->source,
        .bssid = {bssid[0], bssid[1], bssid[2], bssid[3], bssid[4], bssid[5]},
    };
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_set_blob(nvs, NVS_KEY, &s, sizeof(s));
        if (err == ESP_OK) {
            err = nvs_commit(nvs);
        }
        nvs_close(nvs);
    }
    return err;
}

static void report(app_locate_progress_cb_t cb, void *ctx, app_locate_step_t step, app_locate_result_t r,
                   const char *text)
{
    if (cb) {
        cb(step, r, text, ctx);
    }
}

esp_err_t app_locate_online(app_locate_fix_t *out, char *buf, size_t cap, app_locate_progress_cb_t progress,
                            void *ctx)
{
    ESP_RETURN_ON_FALSE(out && buf && cap >= 4096, ESP_ERR_INVALID_ARG, TAG, "args");
    char text[24];
    size_t found = 0;
    report(progress, ctx, APP_LOCATE_STEP_SCAN, APP_LOCATE_ACTIVE, "");
    esp_err_t err = app_net_scan(s_scan, APS_MAX, &found);
    for (size_t i = 0; i < found; ++i) {
        memcpy(s_aps[i].bssid, s_scan[i].bssid, 6);
        s_aps[i].rssi_dbm = s_scan[i].rssi_dbm;
        s_aps[i].channel = s_scan[i].channel;
    }
    snprintf(text, sizeof(text), "%u networks", (unsigned)found);
    report(progress, ctx, APP_LOCATE_STEP_SCAN, err == ESP_OK && found ? APP_LOCATE_OK : APP_LOCATE_FAILED,
           err == ESP_OK ? text : "scan failed");
    if (err != ESP_OK) {
        found = 0;      /* still worth asking for the IP fallback */
    }

    report(progress, ctx, APP_LOCATE_STEP_POSITION, APP_LOCATE_ACTIVE, "");
    const size_t len = codec_geolocate_request(s_aps, found, buf, cap);
    memset(s_aps, 0, sizeof(s_aps));
    memset(s_scan, 0, sizeof(s_scan));
    ESP_RETURN_ON_FALSE(len > 0, ESP_ERR_NO_MEM, TAG, "request");
    app_net_reply_t reply;
    /* The reply reuses buf: esp_http_client sends the body before reading. */
    char *body = buf + len + 1;
    err = app_net_http(GEOLOCATE_URL, buf, body, cap - len - 1, HTTP_TIMEOUT_MS, &reply);
    codec_fix_t fix;
    const bool ok = err == ESP_OK && reply.status == 200 && codec_geolocate_decode(body, reply.len, &fix);
    ESP_LOGI(TAG, "BeaconDB: HTTP %d, %u APs, %s", reply.status, (unsigned)found,
             ok ? (fix.ip_fallback ? "IP fallback" : "Wi-Fi fix") : "no fix");
    if (!ok) {
        report(progress, ctx, APP_LOCATE_STEP_POSITION, APP_LOCATE_FAILED,
               reply.status == 404 ? "unknown here" : (reply.status ? "service error" : "no answer"));
        report(progress, ctx, APP_LOCATE_STEP_IP, APP_LOCATE_FAILED, "no fix");
        return ESP_ERR_NOT_FOUND;
    }
    if (fix.ip_fallback) {
        report(progress, ctx, APP_LOCATE_STEP_POSITION, APP_LOCATE_FAILED, "unknown here");
        snprintf(text, sizeof(text), "\xC2\xB1%u km", (unsigned)(fix.accuracy_m / 1000.0f + 0.5f));
        report(progress, ctx, APP_LOCATE_STEP_IP, APP_LOCATE_OK, text);
    } else {
        snprintf(text, sizeof(text), "\xC2\xB1%u m", (unsigned)(fix.accuracy_m + 0.5f));
        report(progress, ctx, APP_LOCATE_STEP_POSITION, APP_LOCATE_OK, text);
        report(progress, ctx, APP_LOCATE_STEP_IP, APP_LOCATE_SKIPPED, "not needed");
    }
    *out = (app_locate_fix_t) {.lat_deg = fix.lat_deg, .lon_deg = fix.lon_deg, .accuracy_m = fix.accuracy_m,
                               .source = fix.ip_fallback ? APP_LOCATE_IP : APP_LOCATE_WIFI};
    return ESP_OK;
}
