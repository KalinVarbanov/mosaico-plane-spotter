// SPDX-License-Identifier: Apache-2.0
#pragma once

/* Portable compass math for Plane Spotter: magnetometer hard-iron
 * self-calibration (sphere fit), tilt-compensated heading and smoothing.
 * C99 + libm, no allocation, no IDF.
 *
 * Frames: vectors are in the panel frame (x right, y toward the top edge,
 * z out of the screen). Accelerometer readings are in g and point up at rest
 * (+1 g on the axis that points away from the ground). Magnetometer units are
 * arbitrary but must be the same for every call on one fit. */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------- sensor mounting ------------------------------------------------ */

/** Sensor axes to panel axes: panel[i] = sign[i] * sensor[axis[i]]. */
typedef struct {
    uint8_t axis[3];
    int8_t sign[3];
} heading_mount_t;

void heading_mount_apply(const heading_mount_t *mount, const float sensor[3], float panel[3]);

/* ---------- hard-iron self-calibration -------------------------------------- */

#define HEADING_FIT_BINS 6          /* +x -x +y -y +z -z around the sample mean */
#define HEADING_FIT_RING 32         /* recent samples kept to count directions */

/** Running sphere fit |m - c| = r over samples taken while the board turns.
 *  Only samples that moved at least a step from the last accepted one are
 *  used, old ones fade out, and a weak pull toward the previous solution keeps
 *  unobserved axes where they were (a flat turn cannot observe the z offset). */
typedef struct {
    double ata[4][4];
    double atb[4];
    float center[3];
    float radius;               /* meaningless along unobserved axes; use the ratio */
    float field;                /* expected Earth field (sensor units) */
    float step;                 /* minimum move between accepted samples */
    float ring[HEADING_FIT_RING][3];
    uint32_t accepted;
    bool seeded;                /* started from a saved calibration: keep it until new samples cover enough */
} heading_fit_t;

/** Start a fit. field is the expected Earth field magnitude in sensor units
 *  (sets the sample step, 25 %, and the plausible spread of samples for
 *  heading_fit_ready(), 0.3..1.6 x field). center/radius from a previous
 *  calibration (NVS), or NULL / 0. */
void heading_fit_init(heading_fit_t *fit, float field, const float center[3], float radius);

/** Add a raw sample. Returns true when it was used (the solution was updated). */
bool heading_fit_add(heading_fit_t *fit, const float raw[3]);

/** True once the samples cover enough directions to trust the centre. */
bool heading_fit_ready(const heading_fit_t *fit);

/** raw minus the centre. Returns |result| / radius (about 1 without
 *  interference; 0 if the fit has no radius yet). */
float heading_fit_correct(const heading_fit_t *fit, const float raw[3], float out[3]);

/* ---------- heading -------------------------------------------------------- */

/** Magnetic heading in degrees [0, 360) of the direction the user faces:
 *  the top edge when the board lies flat, the back of the board when it
 *  stands upright facing the user, a blend in between. False while the board
 *  accelerates (|accel| far from 1 g) or the direction is undefined. */
bool heading_compute(const float accel_g[3], const float mag[3], float *heading_deg);

/** Smooths headings across the 359/0 wrap with time constant tau_s. */
typedef struct {
    float s, c;
    bool init;
} heading_filter_t;

float heading_filter_update(heading_filter_t *f, float heading_deg, float dt_s, float tau_s);

/** Smallest signed difference a - b in degrees, in (-180, 180]. */
float heading_diff(float a_deg, float b_deg);

#ifdef __cplusplus
}
#endif
