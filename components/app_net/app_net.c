// SPDX-License-Identifier: Apache-2.0
#include "app_net.h"

#include <stdlib.h>
#include <string.h>

#include "app_config.h"
#include "esp_check.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "mbedtls/platform_util.h"

static const char *TAG = "app_net";

#define BIT_CONNECTED BIT0
#define USER_AGENT_LEN 64
#define SCAN_RECORDS_MAX 32
#define RETRY_MIN_MS 1000
#define RETRY_MAX_MS 30000
#define NOMAP_SUFFIX "_nomap"

/* Module context: one station per device. Event handlers run on the default
 * event loop task; the rest on the caller's task. */
static struct {
    EventGroupHandle_t events;
    SemaphoreHandle_t http_lock;
    esp_timer_handle_t retry_timer;
    esp_netif_t *netif;
    volatile app_net_state_t state;
    uint32_t retry_ms;
    char user_agent[USER_AGENT_LEN];
    wifi_ap_record_t scan[SCAN_RECORDS_MAX];    /* instance buffer, not on the stack */
} net;

static void retry_connect(void *arg)
{
    (void)arg;
    (void)esp_wifi_connect();
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)data;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        (void)esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(net.events, BIT_CONNECTED);
        net.state = APP_NET_CONNECTING;
        /* Back off so a missing router does not keep the radio busy. */
        (void)esp_timer_start_once(net.retry_timer, (uint64_t)net.retry_ms * 1000u);
        net.retry_ms = net.retry_ms * 2 > RETRY_MAX_MS ? RETRY_MAX_MS : net.retry_ms * 2;
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        net.retry_ms = RETRY_MIN_MS;
        net.state = APP_NET_CONNECTED;
        xEventGroupSetBits(net.events, BIT_CONNECTED);
        ESP_LOGI(TAG, "connected");
    }
}

esp_err_t app_net_start(const char *user_agent)
{
    ESP_RETURN_ON_FALSE(!net.events, ESP_ERR_INVALID_STATE, TAG, "started twice");
    net.events = xEventGroupCreate();
    net.http_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(net.events && net.http_lock, ESP_ERR_NO_MEM, TAG, "sync objects");
    strlcpy(net.user_agent, user_agent ? user_agent : "PlaneSpotter", sizeof(net.user_agent));
    net.retry_ms = RETRY_MIN_MS;

    app_config_wifi_t creds;
    esp_err_t err = app_config_load_wifi(&creds);
    if (err != ESP_OK) {
        mbedtls_platform_zeroize(&creds, sizeof(creds));
        net.state = APP_NET_NO_CONFIG;
        return err;
    }
    wifi_config_t wcfg = {0};
    memcpy(wcfg.sta.ssid, creds.ssid, strnlen(creds.ssid, sizeof(wcfg.sta.ssid)));
    memcpy(wcfg.sta.password, creds.password, strnlen(creds.password, sizeof(wcfg.sta.password)));
    wcfg.sta.threshold.authmode = creds.password[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    mbedtls_platform_zeroize(&creds, sizeof(creds));

    /* The driver logs the SSID on connect at INFO; shared settings stay out of logs. */
    esp_log_level_set("wifi", ESP_LOG_WARN);
    err = esp_netif_init();
    if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) {
        err = esp_event_loop_create_default();
    }
    if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) {
        net.netif = esp_netif_create_default_wifi_sta();
        err = net.netif ? ESP_OK : ESP_ERR_NO_MEM;
    }
    if (err == ESP_OK) {
        (void)esp_netif_set_hostname(net.netif, "plane-spotter");
        const wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
        err = esp_wifi_init(&cfg);
    }
    const esp_timer_create_args_t targs = {.callback = retry_connect, .name = "net_retry"};
    if (err == ESP_OK) {
        err = esp_timer_create(&targs, &net.retry_timer);
    }
    if (err == ESP_OK) {
        err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    }
    if (err == ESP_OK) {
        err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    }
    if (err == ESP_OK) {
        err = esp_wifi_set_storage(WIFI_STORAGE_RAM);   /* never persist the shared credentials */
    }
    if (err == ESP_OK) {
        err = esp_wifi_set_mode(WIFI_MODE_STA);
    }
    if (err == ESP_OK) {
        err = esp_wifi_set_config(WIFI_IF_STA, &wcfg);
    }
    mbedtls_platform_zeroize(&wcfg, sizeof(wcfg));
    if (err == ESP_OK) {
        net.state = APP_NET_CONNECTING;
        err = esp_wifi_start();
    }
    if (err != ESP_OK) {
        net.state = APP_NET_OFF;
        ESP_LOGE(TAG, "Wi-Fi start failed (%s)", esp_err_to_name(err));
    }
    return err;
}

app_net_state_t app_net_state(void)
{
    return net.state;
}

bool app_net_wait_connected(uint32_t timeout_ms)
{
    if (!net.events || net.state == APP_NET_NO_CONFIG || net.state == APP_NET_OFF) {
        return false;
    }
    return (xEventGroupWaitBits(net.events, BIT_CONNECTED, pdFALSE, pdTRUE, pdMS_TO_TICKS(timeout_ms)) &
            BIT_CONNECTED) != 0;
}

bool app_net_bssid(uint8_t out[6])
{
    wifi_ap_record_t ap;
    if (net.state != APP_NET_CONNECTED || esp_wifi_sta_get_ap_info(&ap) != ESP_OK) {
        return false;
    }
    memcpy(out, ap.bssid, 6);
    return true;
}

static bool nomap(const uint8_t *ssid)
{
    const size_t n = strnlen((const char *)ssid, 33), k = sizeof(NOMAP_SUFFIX) - 1;
    return n >= k && memcmp(ssid + n - k, NOMAP_SUFFIX, k) == 0;
}

esp_err_t app_net_scan(app_net_ap_t *out, size_t max, size_t *count)
{
    ESP_RETURN_ON_FALSE(out && count, ESP_ERR_INVALID_ARG, TAG, "args");
    *count = 0;
    ESP_RETURN_ON_FALSE(net.state == APP_NET_CONNECTED, ESP_ERR_INVALID_STATE, TAG, "not connected");
    const wifi_scan_config_t cfg = {.show_hidden = true, .scan_type = WIFI_SCAN_TYPE_ACTIVE};
    ESP_RETURN_ON_ERROR(esp_wifi_scan_start(&cfg, true), TAG, "scan");
    uint16_t n = SCAN_RECORDS_MAX;
    ESP_RETURN_ON_ERROR(esp_wifi_scan_get_ap_records(&n, net.scan), TAG, "records");
    /* Records arrive sorted by RSSI. SSIDs are only read for the opt-out. */
    for (uint16_t i = 0; i < n && *count < max; ++i) {
        if (nomap(net.scan[i].ssid)) {
            continue;
        }
        memcpy(out[*count].bssid, net.scan[i].bssid, 6);
        out[*count].rssi_dbm = net.scan[i].rssi;
        out[*count].channel = net.scan[i].primary;
        ++*count;
    }
    memset(net.scan, 0, sizeof(net.scan));
    return ESP_OK;
}

static esp_err_t on_http_event(esp_http_client_event_t *evt)
{
    app_net_reply_t *reply = evt->user_data;
    if (evt->event_id == HTTP_EVENT_ON_HEADER && reply && evt->header_key && evt->header_value &&
        strcasecmp(evt->header_key, "Retry-After") == 0) {
        reply->retry_after_s = (uint32_t)strtoul(evt->header_value, NULL, 10);
    }
    return ESP_OK;
}

esp_err_t app_net_http(const char *url, const char *post_json, char *buf, size_t cap, uint32_t timeout_ms,
                       app_net_reply_t *reply)
{
    ESP_RETURN_ON_FALSE(url && buf && cap > 1 && reply, ESP_ERR_INVALID_ARG, TAG, "args");
    memset(reply, 0, sizeof(*reply));
    buf[0] = '\0';
    ESP_RETURN_ON_FALSE(net.state == APP_NET_CONNECTED, ESP_ERR_INVALID_STATE, TAG, "offline");
    ESP_RETURN_ON_FALSE(xSemaphoreTake(net.http_lock, pdMS_TO_TICKS(timeout_ms)) == pdTRUE, ESP_ERR_TIMEOUT, TAG,
                        "busy");
    const esp_http_client_config_t cfg = {
        .url = url,
        .method = post_json ? HTTP_METHOD_POST : HTTP_METHOD_GET,
        .timeout_ms = (int)timeout_ms,
        .user_agent = net.user_agent,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = on_http_event,
        .user_data = reply,
        .buffer_size = 2048,
        .keep_alive_enable = false,
    };
    esp_err_t err = ESP_ERR_NO_MEM;
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client) {
        const int body_len = post_json ? (int)strlen(post_json) : 0;
        if (post_json) {
            (void)esp_http_client_set_header(client, "Content-Type", "application/json");
        }
        (void)esp_http_client_set_header(client, "Accept", "application/json");
        err = esp_http_client_open(client, body_len);
        if (err == ESP_OK && body_len && esp_http_client_write(client, post_json, body_len) != body_len) {
            err = ESP_FAIL;
        }
        if (err == ESP_OK) {
            (void)esp_http_client_fetch_headers(client);
            reply->status = esp_http_client_get_status_code(client);
            size_t n = 0;
            int r;
            while (n + 1 < cap && (r = esp_http_client_read(client, buf + n, (int)(cap - 1 - n))) > 0) {
                n += (size_t)r;
            }
            if (n + 1 >= cap) {
                char probe;
                reply->truncated = esp_http_client_read(client, &probe, 1) > 0;
            }
            buf[n] = '\0';
            reply->len = n;
            err = reply->status > 0 ? ESP_OK : ESP_FAIL;
        }
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
    }
    xSemaphoreGive(net.http_lock);
    return err;
}
