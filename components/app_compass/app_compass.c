// SPDX-License-Identifier: Apache-2.0
#include "app_compass.h"

#include <math.h>
#include <string.h>

#include "app_heading.h"
#include "bsp/esp_mosaico.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "iot_button.h"
#include "nvs.h"

static const char *TAG = "app_compass";

#define SENSOR_TASK_STACK   4096
#define SENSOR_TASK_PRIO    4
#define MOTOR_TASK_STACK    2560
#define MOTOR_TASK_PRIO     4
#define MOTOR_QUEUE_LEN     4

#define ACCEL_FULL_SCALE_G  4.0f
#define RAW_FULL_SCALE      32768.0f
/* BMM150 fixed-point output (the BSP builds it without floating point) is
 * whole uT (bmm150.c "in micro-tesla, int16_t"); the Earth field is 25..65 uT
 * (Sofia about 48, horizontal about 24). Noise is about +/-3 uT per sample, so
 * the fit gets the mean of FIT_AVERAGE samples and a 12 uT step (app_heading:
 * 25 % of field). Pressing the AI button shifts the reading by 25..50 uT for
 * as long as it is held; the 1 s filter absorbs a click. */
#define LOOP_PERIOD_MS      100     /* BMM150 regular preset: 10 Hz */
#define FIELD_HINT          48.0f
#define FIT_AVERAGE         4
#define FILTER_TAU_S        1.0f    /* noise is about +/-12 deg per sample on a 24 uT horizontal field */
#define DISTURBED_LOW       0.75f   /* |field| / calibrated radius outside this band */
#define DISTURBED_HIGH      1.25f

#define CAL_NAMESPACE       "ps_compass"
#define CAL_KEY             "cal"
#define CAL_FORMAT          5u      /* 1..4: noise fits, unmapped frame, unpaced loop: ignored */
#define CAL_SAVE_MIN_US     (60 * 1000000LL)
#define CAL_SAVE_MOVE       0.05f   /* save again once the centre moved 5 % of the radius */

#define DIAG_US             (60 * 1000000LL) /* one state line a minute */

/* Sensor axes to panel axes (x right, y toward the top edge, z out of the
 * screen). BMI270: verified in projects/attitude. BMM150: see below and
 * README.md "Mounting". */
static const heading_mount_t IMU_MOUNT = {.axis = {0, 1, 2}, .sign = {1, 1, 1}};
/* BMM150 0x11 sits upside down: from N/S/E/W marks on the board (2026-12-04),
 * top edge north gives the field along sensor -x, and turning the board
 * clockwise turns the field the mirrored way. Proper rotation (det +1). */
static const heading_mount_t MAG_MOUNT = {.axis = {1, 0, 2}, .sign = {-1, -1, -1}};

typedef struct {
    uint32_t format;
    float center[3];
    float radius;
} stored_cal_t;

/* Module context. The sensor task owns fit/filter; the published reading is
 * shared with the UI task under the spinlock. */
static struct {
    portMUX_TYPE lock;
    ps_heading_t reading;
    bool fresh;
    unsigned presses;
    QueueHandle_t motor_queue;
    button_handle_t button;
    heading_fit_t fit;
    heading_filter_t filter;
    float fit_sum[3];
    int fit_n;
    float saved_center[3];
    bool saved;
    int64_t saved_at;
    ps_sensors_t hooks;
} compass = {.lock = portMUX_INITIALIZER_UNLOCKED};

/* ---------- hooks (UI task) -------------------------------------------------- */

static bool take_heading(void *ctx, ps_heading_t *out)
{
    (void)ctx;
    taskENTER_CRITICAL(&compass.lock);
    const bool fresh = compass.fresh;
    *out = compass.reading;
    compass.fresh = false;
    taskEXIT_CRITICAL(&compass.lock);
    return fresh;
}

static unsigned take_presses(void *ctx)
{
    (void)ctx;
    taskENTER_CRITICAL(&compass.lock);
    const unsigned n = compass.presses;
    compass.presses = 0;
    taskEXIT_CRITICAL(&compass.lock);
    return n;
}

static void haptic(void *ctx, ps_haptic_t pattern)
{
    (void)ctx;
    if (compass.motor_queue) {
        (void)xQueueSend(compass.motor_queue, &pattern, 0);
    }
}

/* ---------- motor and button --------------------------------------------------- */

static void motor_pulse(uint8_t strength, uint32_t on_ms)
{
    if (bsp_motor_set_strength(strength) != ESP_OK) {
        (void)bsp_motor_set(true);
    }
    vTaskDelay(pdMS_TO_TICKS(on_ms));
    (void)bsp_motor_set(false);
}

static void motor_task(void *arg)
{
    (void)arg;
    ps_haptic_t pattern;
    for (;;) {
        if (xQueueReceive(compass.motor_queue, &pattern, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (pattern == PS_HAPTIC_ALERT) {
            motor_pulse(80, 120);
            vTaskDelay(pdMS_TO_TICKS(110));
            motor_pulse(80, 120);
        } else {
            motor_pulse(60, 22);
        }
    }
}

static void on_ai_click(void *button, void *ctx)
{
    (void)button;
    (void)ctx;
    taskENTER_CRITICAL(&compass.lock);
    ++compass.presses;
    taskEXIT_CRITICAL(&compass.lock);
}

/* ---------- calibration storage (app-owned NVS partition) ------------------------- */

static void cal_load(void)
{
    stored_cal_t cal;
    size_t size = sizeof(cal);
    nvs_handle_t nvs;
    bool ok = false;
    if (nvs_open(CAL_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        ok = nvs_get_blob(nvs, CAL_KEY, &cal, &size) == ESP_OK && size == sizeof(cal) &&
             cal.format == CAL_FORMAT && cal.radius > 0.0f && isfinite(cal.radius);
        nvs_close(nvs);
    }
    heading_fit_init(&compass.fit, FIELD_HINT, ok ? cal.center : NULL, ok ? cal.radius : 0.0f);
    if (ok) {
        memcpy(compass.saved_center, cal.center, sizeof(compass.saved_center));
        compass.saved = true;
        ESP_LOGI(TAG, "calibration loaded: centre %.0f %.0f %.0f, radius %.0f", (double)cal.center[0],
                 (double)cal.center[1], (double)cal.center[2], (double)cal.radius);
    } else {
        ESP_LOGI(TAG, "no calibration yet: turn the board once");
    }
}

/* Direction marks from the axis check builds (2026-12-04): free their space. */
static void erase_debug_keys(void)
{
    static const char *const keys[] = {"marks", "marks3", "marks4", "marks5", "marks6"};
    nvs_handle_t nvs;
    if (nvs_open(CAL_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK) {
        return;
    }
    bool erased = false;
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        erased |= nvs_erase_key(nvs, keys[i]) == ESP_OK;
    }
    if (erased) {
        (void)nvs_commit(nvs);
    }
    nvs_close(nvs);
}

static void cal_maybe_save(int64_t now)
{
    if (!heading_fit_ready(&compass.fit)) {
        return;
    }
    const float *c = compass.fit.center;
    const float d[3] = {c[0] - compass.saved_center[0], c[1] - compass.saved_center[1], c[2] - compass.saved_center[2]};
    const float moved = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (compass.saved && (moved < CAL_SAVE_MOVE * compass.fit.radius || now - compass.saved_at < CAL_SAVE_MIN_US)) {
        return;
    }
    const stored_cal_t cal = {.format = CAL_FORMAT, .center = {c[0], c[1], c[2]}, .radius = compass.fit.radius};
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(CAL_NAMESPACE, NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_set_blob(nvs, CAL_KEY, &cal, sizeof(cal));
        if (err == ESP_OK) {
            err = nvs_commit(nvs);
        }
        nvs_close(nvs);
    }
    compass.saved_at = now;     /* also after a failure: do not retry every sample */
    if (err == ESP_OK) {
        memcpy(compass.saved_center, cal.center, sizeof(compass.saved_center));
        compass.saved = true;
        ESP_LOGI(TAG, "calibration saved: centre %.0f %.0f %.0f, radius %.0f", (double)c[0], (double)c[1],
                 (double)c[2], (double)cal.radius);
    } else {
        ESP_LOGW(TAG, "calibration not saved (%s)", esp_err_to_name(err));
    }
}

/* ---------- sensor task -------------------------------------------------------- */

static bool read_accel(struct bmi2_dev *dev, float panel[3])
{
    struct bmi2_sens_data data = {0};
    if (bmi2_get_sensor_data(&data, dev) != BMI2_OK) {
        return false;
    }
    const float k = ACCEL_FULL_SCALE_G / RAW_FULL_SCALE;
    const float a[3] = {data.acc.x * k, data.acc.y * k, data.acc.z * k};
    heading_mount_apply(&IMU_MOUNT, a, panel);
    return true;
}

static void sensor_task(void *arg)
{
    (void)arg;
    struct bmi2_dev *dev = bsp_imu_get_handle();
    int64_t last = esp_timer_get_time(), next_diag = last;
    uint32_t failures = 0;
    TickType_t wake = xTaskGetTickCount();
    bool was_ready = heading_fit_ready(&compass.fit) || compass.saved;
    for (;;) {
        /* bsp_magnetometer_read() returns the latest sample without waiting
         * (measured: the loop spun at about 560 Hz), so pace the loop at the
         * BMM150 rate (10 Hz regular preset). */
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(LOOP_PERIOD_MS));
        struct bmm150_mag_data m0 = {0};
        float accel[3];
        const esp_err_t e0 = bsp_magnetometer_read(BSP_MAGNETOMETER_0, &m0);
        if (e0 != ESP_OK || !read_accel(dev, accel)) {
            if ((++failures % 50u) == 1u) {
                ESP_LOGW(TAG, "sensor read failed (%u)", (unsigned)failures);
            }
            continue;
        }
        const int64_t now = esp_timer_get_time();
        const float dt = (float)(now - last) * 1e-6f;
        last = now;

        const float raw[3] = {(float)m0.x, (float)m0.y, (float)m0.z};
        float mag[3], cal[3];
        heading_mount_apply(&MAG_MOUNT, raw, mag);
        for (int i = 0; i < 3; ++i) {
            compass.fit_sum[i] += mag[i];
        }
        if (++compass.fit_n == FIT_AVERAGE) {
            const float mean[3] = {compass.fit_sum[0] / FIT_AVERAGE, compass.fit_sum[1] / FIT_AVERAGE,
                                   compass.fit_sum[2] / FIT_AVERAGE};
            (void)heading_fit_add(&compass.fit, mean);
            memset(compass.fit_sum, 0, sizeof(compass.fit_sum));
            compass.fit_n = 0;
        }
        const bool ready = compass.saved || heading_fit_ready(&compass.fit);
        if (ready && !was_ready) {
            ESP_LOGI(TAG, "calibrated after %u samples", (unsigned)compass.fit.accepted);
        }
        was_ready = ready;
        const float ratio = heading_fit_correct(&compass.fit, mag, cal);
        float h;
        const bool valid = heading_compute(accel, cal, &h);
        if (valid) {
            h = heading_filter_update(&compass.filter, h, dt, FILTER_TAU_S);
        }
        taskENTER_CRITICAL(&compass.lock);
        if (valid) {
            compass.reading.heading_deg = h;
        }
        compass.reading.valid = valid;
        compass.reading.calibrated = ready;
        compass.reading.disturbed = ready && (ratio < DISTURBED_LOW || ratio > DISTURBED_HIGH);
        compass.fresh = true;
        taskEXIT_CRITICAL(&compass.lock);
        cal_maybe_save(now);
        if (now >= next_diag) {
            next_diag = now + DIAG_US;
            const float *fc = compass.fit.center;
            ESP_LOGI(TAG, "mag %d %d %d acc %.2f %.2f %.2f | c %.0f %.0f %.0f r %.0f | cal %.0f %.0f %.0f"
                     " | hdg %.0f%s ratio %.2f ready %d n %u",
                     m0.x, m0.y, m0.z, (double)accel[0], (double)accel[1], (double)accel[2],
                     (double)fc[0], (double)fc[1], (double)fc[2], (double)compass.fit.radius, (double)cal[0],
                     (double)cal[1], (double)cal[2], (double)compass.reading.heading_deg, valid ? "" : "?",
                     (double)ratio, ready, (unsigned)compass.fit.accepted);
        }
    }
}

/* ---------- start ------------------------------------------------------------- */

static esp_err_t start_compass(void)
{
    ESP_RETURN_ON_ERROR(bsp_imu_init(), TAG, "BMI270 init");
    bsp_imu_config_t config = BSP_IMU_CONFIG_DEFAULT();
    config.accel_odr = BMI2_ACC_ODR_100HZ;
    config.accel_range = BMI2_ACC_RANGE_4G;
    ESP_RETURN_ON_ERROR(bsp_imu_start(&config), TAG, "BMI270 start");
    ESP_RETURN_ON_FALSE(bsp_imu_get_handle(), ESP_ERR_INVALID_STATE, TAG, "BMI270 handle");
    ESP_RETURN_ON_ERROR(bsp_magnetometer_init(BSP_MAGNETOMETER_0), TAG, "BMM150 init");
    cal_load();
    erase_debug_keys();
    ESP_RETURN_ON_FALSE(xTaskCreate(sensor_task, "compass", SENSOR_TASK_STACK, NULL, SENSOR_TASK_PRIO, NULL) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "sensor task");
    return ESP_OK;
}

esp_err_t app_compass_start(const ps_sensors_t **out)
{
    ESP_RETURN_ON_FALSE(out, ESP_ERR_INVALID_ARG, TAG, "out is null");
    *out = NULL;
    ESP_RETURN_ON_FALSE(!compass.hooks.ctx && !compass.hooks.haptic, ESP_ERR_INVALID_STATE, TAG, "started twice");

    if (bsp_motor_init() == ESP_OK) {
        compass.motor_queue = xQueueCreate(MOTOR_QUEUE_LEN, sizeof(ps_haptic_t));
        if (compass.motor_queue &&
            xTaskCreate(motor_task, "motor", MOTOR_TASK_STACK, NULL, MOTOR_TASK_PRIO, NULL) != pdPASS) {
            vQueueDelete(compass.motor_queue);
            compass.motor_queue = NULL;
        }
    }
    if (compass.motor_queue) {
        compass.hooks.haptic = haptic;
    } else {
        ESP_LOGW(TAG, "vibration motor unavailable");
    }

    button_handle_t buttons[BSP_BUTTON_NUM] = {0};
    int count = 0;
    if (bsp_iot_button_create(buttons, &count, BSP_BUTTON_NUM) == ESP_OK && count > BSP_BUTTON_AI &&
        iot_button_register_cb(buttons[BSP_BUTTON_AI], BUTTON_SINGLE_CLICK, NULL, on_ai_click, NULL) == ESP_OK) {
        compass.button = buttons[BSP_BUTTON_AI];
        compass.hooks.take_presses = take_presses;
    } else {
        ESP_LOGW(TAG, "AI button unavailable");
    }

    const esp_err_t err = start_compass();
    if (err == ESP_OK) {
        compass.hooks.take_heading = take_heading;
    } else {
        ESP_LOGE(TAG, "compass unavailable (%s)", esp_err_to_name(err));
    }
    if (!compass.hooks.take_heading && !compass.hooks.haptic && !compass.hooks.take_presses) {
        return err != ESP_OK ? err : ESP_ERR_NOT_FOUND;
    }
    compass.hooks.ctx = &compass;
    *out = &compass.hooks;
    return ESP_OK;
}
