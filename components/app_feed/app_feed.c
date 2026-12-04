// SPDX-License-Identifier: Apache-2.0
#include "app_feed.h"

#include <stdio.h>
#include <string.h>

#include "app_codec.h"
#include "app_locate.h"
#include "app_net.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "app_feed";

#define TASK_STACK 10240            /* esp_http_client + TLS handshake */
#define TASK_PRIORITY 3             /* below the GSP render task */
#define BODY_CAP (512 * 1024)       /* ~300 aircraft within 250 NM is ~250 KB uncompressed */
#define HTTP_TIMEOUT_MS 10000
#define CONNECT_WAIT_MS 20000       /* then show what we have and keep trying */
#define OFFLINE_MS 15000            /* no batch for this long: OFFLINE */
#define RELOCATE_RETRY_MS 60000     /* no fix at all: try again */
#define BSSID_CHECK_MS 60000        /* network changed? then locate again */
#define LOOP_MS 200
#define ROUTE_URL "https://api.adsbdb.com/v0/callsign/"
#define USER_AGENT_LEN 64

typedef struct {
    /* Shared with the UI task: only under `lock`, held for copies only. */
    SemaphoreHandle_t lock;
    ps_status_t status;
    bool status_new;
    ps_location_t loc;
    bool loc_new;
    traffic_report_t *batch;        /* TRAFFIC_MAX, PSRAM */
    int batch_n;
    int64_t batch_us;
    bool batch_new;
    float lat, lon, range_nm;
    bool area_set;
    char route_req[9];
    char route_cs[9];
    traffic_route_t route;
    bool route_new;
    bool relocate;
    /* Data task only. */
    char *body;                     /* BODY_CAP, PSRAM */
    traffic_report_t *decoded;      /* TRAFFIC_MAX, PSRAM */
    codec_sources_t sources;
    int64_t last_ok_us;
    bool have_fix;
    bool shared_fix;
    uint8_t fix_bssid[6];
    char user_agent[USER_AGENT_LEN];
} feed_t;

static feed_t s_feed;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* ---------- status (data task writes, UI task reads) ------------------------- */

static void set_step(feed_t *f, int step, ps_step_state_t state, const char *text)
{
    xSemaphoreTake(f->lock, portMAX_DELAY);
    f->status.steps[step].state = state;
    strlcpy(f->status.steps[step].text, text ? text : "", sizeof(f->status.steps[step].text));
    f->status_new = true;
    xSemaphoreGive(f->lock);
}

static void set_feed_state(feed_t *f, ps_feed_state_t feed)
{
    xSemaphoreTake(f->lock, portMAX_DELAY);
    if (f->status.feed != feed) {
        f->status.feed = feed;
        f->status_new = true;
    }
    xSemaphoreGive(f->lock);
}

static void set_locating(feed_t *f, bool locating)
{
    xSemaphoreTake(f->lock, portMAX_DELAY);
    if (f->status.locating != locating) {
        f->status.locating = locating;
        f->status_new = true;
    }
    xSemaphoreGive(f->lock);
}

static void publish_fix(feed_t *f, const app_locate_fix_t *fix)
{
    static const ps_loc_source_t SOURCE[] = {
        [APP_LOCATE_NONE] = PS_LOC_NONE, [APP_LOCATE_SHARED] = PS_LOC_SHARED, [APP_LOCATE_WIFI] = PS_LOC_WIFI,
        [APP_LOCATE_IP] = PS_LOC_IP, [APP_LOCATE_CACHED] = PS_LOC_CACHED,
    };
    xSemaphoreTake(f->lock, portMAX_DELAY);
    f->loc = (ps_location_t) {.lat_deg = fix->lat_deg, .lon_deg = fix->lon_deg, .accuracy_m = fix->accuracy_m,
                              .source = SOURCE[fix->source]};
    f->loc_new = true;
    xSemaphoreGive(f->lock);
    f->have_fix = true;
}

static void on_locate_progress(app_locate_step_t step, app_locate_result_t result, const char *text, void *ctx)
{
    static const int STEP[] = {
        [APP_LOCATE_STEP_SCAN] = PS_STEP_SCAN, [APP_LOCATE_STEP_POSITION] = PS_STEP_POSITION,
        [APP_LOCATE_STEP_IP] = PS_STEP_IP,
    };
    static const ps_step_state_t STATE[] = {
        [APP_LOCATE_ACTIVE] = PS_STEP_ACTIVE, [APP_LOCATE_OK] = PS_STEP_OK,
        [APP_LOCATE_FAILED] = PS_STEP_FAILED, [APP_LOCATE_SKIPPED] = PS_STEP_SKIPPED,
    };
    set_step(ctx, STEP[step], STATE[result], text);
}

/* ---------- locating ------------------------------------------------------------ */

static void skip_positioning(feed_t *f, const char *why)
{
    set_step(f, PS_STEP_SCAN, PS_STEP_SKIPPED, why);
    set_step(f, PS_STEP_POSITION, PS_STEP_SKIPPED, why);
    set_step(f, PS_STEP_IP, PS_STEP_SKIPPED, why);
}

/* Locate on the current network: shared override, then the cache when the
 * router is the same (force skips it), then BeaconDB. */
static void locate(feed_t *f, bool force)
{
    app_locate_fix_t fix;
    if (app_locate_shared(&fix)) {
        f->shared_fix = true;
        skip_positioning(f, "shared info");
        publish_fix(f, &fix);
        return;
    }
    f->shared_fix = false;
    uint8_t bssid[6], cached_bssid[6];
    const bool have_bssid = app_net_bssid(bssid);
    const bool cached = app_locate_cached(&fix, cached_bssid);
    if (cached && !force && (!have_bssid || !memcmp(bssid, cached_bssid, 6))) {
        skip_positioning(f, have_bssid ? "same network" : "last known");
        publish_fix(f, &fix);
        memcpy(f->fix_bssid, cached_bssid, 6);
        return;
    }
    if (!have_bssid) {
        skip_positioning(f, "no Wi-Fi");
        if (cached) {
            publish_fix(f, &fix);
        }
        return;
    }
    if (app_locate_online(&fix, f->body, BODY_CAP, on_locate_progress, f) == ESP_OK) {
        memcpy(f->fix_bssid, bssid, 6);
        const esp_err_t err = app_locate_save(&fix, bssid);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "fix not cached (%s)", esp_err_to_name(err));
        }
        publish_fix(f, &fix);
    } else if (cached) {
        publish_fix(f, &fix);   /* keep the last known place */
    }
}

/* ---------- traffic ---------------------------------------------------------------- */

static void poll_traffic(feed_t *f, uint32_t *wait_ms)
{
    float lat, lon, range;
    xSemaphoreTake(f->lock, portMAX_DELAY);
    const bool area = f->area_set;
    lat = f->lat;
    lon = f->lon;
    range = f->range_nm;
    xSemaphoreGive(f->lock);
    *wait_ms = LOOP_MS;
    if (!area || app_net_state() != APP_NET_CONNECTED) {
        return;
    }
    uint32_t backoff = 0;
    const int src = codec_source_pick(&f->sources, now_ms(), &backoff);
    if (src < 0) {
        *wait_ms = backoff;
        return;
    }
    char url[128];
    codec_source_url((codec_src_t)src, lat, lon, range, url, sizeof(url));
    app_net_reply_t reply;
    const int64_t t0 = esp_timer_get_time();
    const esp_err_t err = app_net_http(url, NULL, f->body, BODY_CAP, HTTP_TIMEOUT_MS, &reply);
    size_t total = 0, n = 0;
    bool ok = false;
    if (err == ESP_OK && reply.status == 200) {
        n = codec_adsb_decode(f->body, reply.len, f->decoded, TRAFFIC_MAX, &total);
        ok = n > 0 || strstr(f->body, "\"ac\"") != NULL;   /* an empty sky is a valid answer */
    }
    codec_source_result(&f->sources, (codec_src_t)src, ok ? 200 : (reply.status == 200 ? 502 : reply.status),
                        reply.retry_after_s, now_ms());
    ESP_LOGD(TAG, "%s: HTTP %d, %u bytes%s, %u/%u aircraft, %lld ms", codec_source_name((codec_src_t)src),
             reply.status, (unsigned)reply.len, reply.truncated ? " (truncated)" : "", (unsigned)n, (unsigned)total,
             (long long)((esp_timer_get_time() - t0) / 1000));
    if (!ok) {
        ESP_LOGW(TAG, "%s: HTTP %d (%s)", codec_source_name((codec_src_t)src), reply.status, esp_err_to_name(err));
        *wait_ms = 1000;    /* the other source, if it is free */
        return;
    }
    xSemaphoreTake(f->lock, portMAX_DELAY);
    memcpy(f->batch, f->decoded, n * sizeof(f->decoded[0]));
    f->batch_n = (int)n;
    f->batch_us = esp_timer_get_time();
    f->batch_new = true;
    xSemaphoreGive(f->lock);
    f->last_ok_us = esp_timer_get_time();
    *wait_ms = CODEC_POLL_MS;
}

static void poll_route(feed_t *f)
{
    char cs[9];
    xSemaphoreTake(f->lock, portMAX_DELAY);
    memcpy(cs, f->route_req, sizeof(cs));
    f->route_req[0] = '\0';
    xSemaphoreGive(f->lock);
    if (!cs[0] || app_net_state() != APP_NET_CONNECTED) {
        return;
    }
    char url[64];
    snprintf(url, sizeof(url), ROUTE_URL "%s", cs);
    app_net_reply_t reply;
    traffic_route_t route = {0};
    /* adsbdb answers an unknown callsign with 404 and a JSON body. */
    const esp_err_t err = app_net_http(url, NULL, f->body, BODY_CAP, HTTP_TIMEOUT_MS, &reply);
    const codec_route_result_t res = err == ESP_OK ? codec_adsbdb_route(f->body, reply.len, &route) : CODEC_ROUTE_BAD;
    ESP_LOGI(TAG, "route %s: %s %s", cs, res == CODEC_ROUTE_OK ? route.from : "-",
             res == CODEC_ROUTE_OK ? route.to : (res == CODEC_ROUTE_UNKNOWN ? "unknown" : "no answer"));
    xSemaphoreTake(f->lock, portMAX_DELAY);
    memcpy(f->route_cs, cs, sizeof(cs));
    f->route = route;
    f->route.valid = res == CODEC_ROUTE_OK;
    f->route_new = true;
    xSemaphoreGive(f->lock);
}

static ps_feed_state_t feed_state(const feed_t *f)
{
    if (app_net_state() == APP_NET_NO_CONFIG) {
        return PS_FEED_NO_WIFI;
    }
    if (f->last_ok_us && esp_timer_get_time() - f->last_ok_us < (int64_t)OFFLINE_MS * 1000) {
        return PS_FEED_LIVE;
    }
    return f->last_ok_us || app_net_state() == APP_NET_CONNECTED ? PS_FEED_OFFLINE : PS_FEED_CONNECTING;
}

/* ---------- data task -------------------------------------------------------------- */

/* Boot or "locate again": the locating screen walks through every step. */
static void locating_sequence(feed_t *f, bool force)
{
    xSemaphoreTake(f->lock, portMAX_DELAY);
    memset(f->status.steps, 0, sizeof(f->status.steps));
    f->status.locating = true;
    f->status_new = true;
    xSemaphoreGive(f->lock);

    set_step(f, PS_STEP_WIFI, PS_STEP_ACTIVE, "");
    if (app_net_state() == APP_NET_NO_CONFIG) {
        set_step(f, PS_STEP_WIFI, PS_STEP_FAILED, "set up in Vibe Mode");
        set_feed_state(f, PS_FEED_NO_WIFI);
        locate(f, false);   /* shared info or the cache still work offline */
        set_step(f, PS_STEP_FEED, PS_STEP_FAILED, "needs Wi-Fi");
        if (f->have_fix) {
            vTaskDelay(pdMS_TO_TICKS(1500));
            set_locating(f, false);
        }
        return;
    }
    const bool connected = app_net_wait_connected(CONNECT_WAIT_MS);
    set_step(f, PS_STEP_WIFI, connected ? PS_STEP_OK : PS_STEP_FAILED, connected ? "connected" : "no connection");
    locate(f, force);
    if (!connected) {
        set_step(f, PS_STEP_FEED, PS_STEP_FAILED, "offline");
        set_feed_state(f, PS_FEED_OFFLINE);
        if (f->have_fix) {
            vTaskDelay(pdMS_TO_TICKS(1500));
            set_locating(f, false);
        }
        return;
    }
    if (!f->have_fix) {
        set_step(f, PS_STEP_FEED, PS_STEP_FAILED, "no location");
        return;     /* stays on the locating screen; retried by the loop */
    }
    /* First batch: wait until the UI has sent the area for the new fix. */
    set_step(f, PS_STEP_FEED, PS_STEP_ACTIVE, "");
    for (int i = 0; i < 25; ++i) {
        xSemaphoreTake(f->lock, portMAX_DELAY);
        const bool area = f->area_set;
        xSemaphoreGive(f->lock);
        if (area) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(LOOP_MS));
    }
    uint32_t wait;
    f->last_ok_us = 0;
    poll_traffic(f, &wait);
    char text[PS_STEP_TEXT_LEN];
    xSemaphoreTake(f->lock, portMAX_DELAY);
    snprintf(text, sizeof(text), "%d aircraft", f->batch_n);
    xSemaphoreGive(f->lock);
    set_step(f, PS_STEP_FEED, f->last_ok_us ? PS_STEP_OK : PS_STEP_FAILED, f->last_ok_us ? text : "no answer");
    set_feed_state(f, feed_state(f));
    vTaskDelay(pdMS_TO_TICKS(800));     /* let the result be read */
    set_locating(f, false);
}

static void feed_task(void *arg)
{
    feed_t *f = arg;
    locating_sequence(f, false);
    /* After BeaconDB and the first HTTPS poll: the deepest stack use so far. */
    ESP_LOGI(TAG, "ready, stack headroom %u bytes", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    uint32_t next_poll = now_ms(), next_bssid = now_ms() + BSSID_CHECK_MS;
    uint32_t next_relocate = now_ms() + RELOCATE_RETRY_MS;
    for (;;) {
        xSemaphoreTake(f->lock, portMAX_DELAY);
        const bool relocate = f->relocate;
        f->relocate = false;
        xSemaphoreGive(f->lock);
        const uint32_t t = now_ms();
        if (relocate || (!f->have_fix && (int32_t)(t - next_relocate) >= 0)) {
            f->have_fix = false;
            xSemaphoreTake(f->lock, portMAX_DELAY);
            f->area_set = false;    /* the next area comes with the new fix */
            xSemaphoreGive(f->lock);
            locating_sequence(f, relocate);
            next_relocate = now_ms() + RELOCATE_RETRY_MS;
            next_poll = now_ms() + CODEC_POLL_MS;
            continue;
        }
        if (!f->shared_fix && (int32_t)(t - next_bssid) >= 0) {
            next_bssid = t + BSSID_CHECK_MS;
            uint8_t bssid[6];
            if (f->have_fix && app_net_bssid(bssid) && memcmp(bssid, f->fix_bssid, 6) != 0) {
                ESP_LOGI(TAG, "network changed; locating again");
                locate(f, true);    /* quietly, without the locating screen */
            }
        }
        if ((int32_t)(t - next_poll) >= 0) {
            uint32_t wait;
            poll_traffic(f, &wait);
            next_poll = now_ms() + wait;
        }
        poll_route(f);
        set_feed_state(f, feed_state(f));
        vTaskDelay(pdMS_TO_TICKS(LOOP_MS));
    }
}

/* ---------- hooks (UI task; copies under the lock, never wait for I/O) ----------- */

static bool take_status(void *ctx, ps_status_t *out)
{
    feed_t *f = ctx;
    xSemaphoreTake(f->lock, portMAX_DELAY);
    const bool fresh = f->status_new;
    if (fresh) {
        *out = f->status;
        f->status_new = false;
    }
    xSemaphoreGive(f->lock);
    return fresh;
}

static bool take_location(void *ctx, ps_location_t *out)
{
    feed_t *f = ctx;
    xSemaphoreTake(f->lock, portMAX_DELAY);
    const bool fresh = f->loc_new;
    if (fresh) {
        *out = f->loc;
        f->loc_new = false;
    }
    xSemaphoreGive(f->lock);
    return fresh;
}

static int take_reports(void *ctx, traffic_report_t *out, size_t max)
{
    feed_t *f = ctx;
    int n = -1;
    xSemaphoreTake(f->lock, portMAX_DELAY);
    if (f->batch_new) {
        n = f->batch_n < (int)max ? f->batch_n : (int)max;
        const float lag = (float)(esp_timer_get_time() - f->batch_us) / 1e6f;
        memcpy(out, f->batch, (size_t)n * sizeof(out[0]));
        for (int i = 0; i < n; ++i) {
            out[i].age_s += lag;    /* time spent waiting for the UI */
        }
        f->batch_new = false;
    }
    xSemaphoreGive(f->lock);
    return n;
}

static void set_area(void *ctx, float lat, float lon, float range_nm)
{
    feed_t *f = ctx;
    xSemaphoreTake(f->lock, portMAX_DELAY);
    f->lat = lat;
    f->lon = lon;
    f->range_nm = range_nm;
    f->area_set = true;
    xSemaphoreGive(f->lock);
}

static void request_route(void *ctx, const char *callsign)
{
    feed_t *f = ctx;
    xSemaphoreTake(f->lock, portMAX_DELAY);
    strlcpy(f->route_req, callsign, sizeof(f->route_req));
    xSemaphoreGive(f->lock);
}

static bool take_route(void *ctx, char *callsign, size_t cap, traffic_route_t *route)
{
    feed_t *f = ctx;
    xSemaphoreTake(f->lock, portMAX_DELAY);
    const bool fresh = f->route_new;
    if (fresh) {
        strlcpy(callsign, f->route_cs, cap);
        *route = f->route;
        f->route_new = false;
    }
    xSemaphoreGive(f->lock);
    return fresh;
}

static void relocate(void *ctx)
{
    feed_t *f = ctx;
    xSemaphoreTake(f->lock, portMAX_DELAY);
    f->relocate = true;
    xSemaphoreGive(f->lock);
}

esp_err_t app_feed_start(const app_feed_config_t *config, const ps_platform_t **hooks)
{
    static const ps_platform_t HOOKS = {
        .take_status = take_status, .take_location = take_location, .take_reports = take_reports,
        .set_area = set_area, .request_route = request_route, .take_route = take_route, .relocate = relocate,
        .ctx = &s_feed,
    };
    ESP_RETURN_ON_FALSE(config && hooks, ESP_ERR_INVALID_ARG, TAG, "args");
    *hooks = NULL;
    feed_t *f = &s_feed;
    ESP_RETURN_ON_FALSE(!f->lock, ESP_ERR_INVALID_STATE, TAG, "started twice");
    f->lock = xSemaphoreCreateMutex();
    f->body = heap_caps_malloc(BODY_CAP, MALLOC_CAP_SPIRAM);
    f->batch = heap_caps_calloc(TRAFFIC_MAX, sizeof(traffic_report_t), MALLOC_CAP_SPIRAM);
    f->decoded = heap_caps_calloc(TRAFFIC_MAX, sizeof(traffic_report_t), MALLOC_CAP_SPIRAM);
    ESP_RETURN_ON_FALSE(f->lock && f->body && f->batch && f->decoded, ESP_ERR_NO_MEM, TAG, "buffers");
    strlcpy(f->user_agent, config->user_agent ? config->user_agent : "PlaneSpotter", sizeof(f->user_agent));
    f->status.feed = PS_FEED_CONNECTING;
    f->status.locating = true;
    f->status_new = true;

    const esp_err_t net_err = app_net_start(f->user_agent);
    if (net_err != ESP_OK && app_net_state() != APP_NET_NO_CONFIG) {
        ESP_LOGW(TAG, "Wi-Fi unavailable (%s); location from shared info or cache only", esp_err_to_name(net_err));
    }
    ESP_RETURN_ON_FALSE(xTaskCreate(feed_task, "ps_feed", TASK_STACK, f, TASK_PRIORITY, NULL) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "task");
    *hooks = &HOOKS;
    return ESP_OK;
}
