// SPDX-License-Identifier: Apache-2.0
#include <stdio.h>

#include "app_compass.h"
#include "app_display.h"
#include "app_feed.h"
#include "app_plane_spotter.h"
#include "esp_app_desc.h"
#include "esp_iris.h"
#include "esp_log.h"
#include "iris_ota_support.h"
#include "iris_screen_mirror.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "ui_bundle.h"

static const char *TAG = "plane_spotter";

#define DEFAULT_RANGE_NM 25.0f
/* User settings live in the app-owned NVS partition (0x200000, see partitions.csv). */
#define SETTINGS_NAMESPACE "plane_spotter"
#define SETTINGS_KEY "settings"
#define SETTINGS_FORMAT 2u
#define DEFAULT_ALERT_NM 5

/* Stored layout; bump SETTINGS_FORMAT when it changes (old blobs are ignored). */
typedef struct {
    uint32_t format;
    app_plane_spotter_settings_t settings;
} stored_settings_t;

/* Format 1 (before map up and the overhead alert); migrated on load. */
typedef struct {
    uint32_t format;
    float range_nm;
    uint16_t min_alt_ft;
    ps_labels_t labels;
    bool hide_ground;
} stored_settings_v1_t;

/* The composition root retains owned handles, never controller internals. */
static struct {
    esp_gsp_handle_t ui;
    app_plane_spotter_handle_t controller;
} application;

static void settings_load(app_plane_spotter_settings_t *out)
{
    *out = (app_plane_spotter_settings_t) {
        .range_nm = DEFAULT_RANGE_NM, .labels = PS_LABELS_ALL, .alert_nm = DEFAULT_ALERT_NM,
    };
    nvs_handle_t nvs;
    if (nvs_open(SETTINGS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return;     /* first boot */
    }
    union {
        stored_settings_t v2;
        stored_settings_v1_t v1;
    } stored;
    size_t size = sizeof(stored);
    const esp_err_t err = nvs_get_blob(nvs, SETTINGS_KEY, &stored, &size);
    nvs_close(nvs);
    if (err != ESP_OK) {
        return;
    }
    /* The controller clamps out-of-range values. */
    if (size == sizeof(stored.v2) && stored.v2.format == SETTINGS_FORMAT) {
        *out = stored.v2.settings;
    } else if (size == sizeof(stored.v1) && stored.v1.format == 1u) {
        out->range_nm = stored.v1.range_nm;
        out->min_alt_ft = stored.v1.min_alt_ft;
        out->labels = stored.v1.labels;
        out->hide_ground = stored.v1.hide_ground;
    }
}

/* Runs on the GSP render task after a user change; a short NVS write. */
static void settings_save(const app_plane_spotter_settings_t *settings, void *ctx)
{
    (void)ctx;
    const stored_settings_t stored = {.format = SETTINGS_FORMAT, .settings = *settings};
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(SETTINGS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_set_blob(nvs, SETTINGS_KEY, &stored, sizeof(stored));
        if (err == ESP_OK) {
            err = nvs_commit(nvs);
        }
        nvs_close(nvs);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Settings not saved (%s)", esp_err_to_name(err));
    }
}

void app_main(void)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_iris_boot_probe());
    ESP_ERROR_CHECK(nvs_flash_init());
    /* Recovery must remain reachable even when the UI bundle cannot be loaded. */
    iris_ota_support_start();

    esp_gsp_config_t config;
    const esp_err_t err = ui_bundle_open(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GSP UI unavailable (0x%x); Recovery RPC remains active", err);
        return;
    }
    esp_gsp_esp_lcd_config_t display;
    const esp_err_t display_err = app_display_init(&display);
    if (display_err != ESP_OK) {
        ESP_LOGE(TAG, "Display unavailable (0x%x); Recovery RPC remains active", display_err);
        return;
    }
    ESP_ERROR_CHECK(iris_screen_mirror_init());
    ESP_ERROR_CHECK(esp_gsp_esp_lcd_start(&config, &display, &application.ui));
    ESP_ERROR_CHECK(iris_screen_mirror_attach(application.ui));
    /* Live data: Wi-Fi, location and traffic on their own task (app_feed). If it
     * cannot start, fall back to simulated traffic so the app stays usable. */
    char user_agent[64];
    snprintf(user_agent, sizeof(user_agent), "PlaneSpotter/%s (ESP-Mosaico)", esp_app_get_description()->version);
    const app_feed_config_t feed_config = {.user_agent = user_agent};
    const ps_platform_t *platform = NULL;
    const esp_err_t feed_err = app_feed_start(&feed_config, &platform);
    if (feed_err != ESP_OK) {
        ESP_LOGE(TAG, "Live feed unavailable (%s); showing simulated traffic", esp_err_to_name(feed_err));
    }
    /* Compass, motor and AI button: optional, the radar works without them. */
    const ps_sensors_t *sensors = NULL;
    const esp_err_t compass_err = app_compass_start(&sensors);
    if (compass_err != ESP_OK) {
        ESP_LOGW(TAG, "Board sensors unavailable (%s)", esp_err_to_name(compass_err));
    }
    app_plane_spotter_config_t ui_config = {
        .demo_traffic = platform == NULL,
        .platform = platform,
        .sensors = sensors,
        .version = esp_app_get_description()->version,
        .settings_changed = settings_save,
    };
    settings_load(&ui_config.settings);
    const esp_gsp_err_t ui_err = app_plane_spotter_create(application.ui, &ui_config, &application.controller);
    if (ui_err != ESP_GSP_OK) {
        ESP_LOGE(TAG, "Controller init failed (%d); Recovery RPC remains active", ui_err);
        return;
    }
    /* GSP retains the callback context; controller lives until reboot. */
    ESP_LOGI(TAG, "Plane Spotter ready");
}
