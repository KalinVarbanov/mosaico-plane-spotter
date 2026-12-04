// SPDX-License-Identifier: Apache-2.0
#pragma once

/* Board sensors for Plane Spotter: BMM150 magnetometer + BMI270 accelerometer
 * compass (tilt compensated, self-calibrating), vibration motor and the AI
 * button. Implements the controller's ps_sensors_t hooks. See README.md. */

#include "app_plane_spotter.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Start the sensor task, motor task and button. On success *out points to
 *  hooks that stay valid until reboot. Partial hardware is fine: a missing
 *  IMU / magnetometer, motor or button only leaves that hook NULL. Fails
 *  only when nothing works. */
esp_err_t app_compass_start(const ps_sensors_t **out);

#ifdef __cplusplus
}
#endif
