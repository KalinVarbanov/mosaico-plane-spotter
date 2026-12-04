// SPDX-License-Identifier: Apache-2.0
#include "app_heading.h"

#include <math.h>
#include <string.h>

#define RAD2DEG 57.29577951f
#define DEG2RAD 0.017453292f

#define FIT_STEP 0.25f          /* accept a sample once it moved 25 % of the field (well above noise) */
#define FIT_SPREAD_MIN 0.3f     /* recent samples must spread 0.3 .. 1.6 x the expected field */
#define FIT_SPREAD_MAX 1.6f
#define FIT_FORGET 0.97         /* old samples fade: about 33 samples of memory */
#define FIT_PRIOR 0.1           /* pull toward the previous centre, in samples */
#define FIT_READY_SAMPLES 10u
#define FIT_READY_BINS 4

#define ACCEL_MIN_G 0.6f
#define ACCEL_MAX_G 1.4f
#define HORIZONTAL_MIN 0.25f    /* facing vector must keep this much horizontal length */

void heading_mount_apply(const heading_mount_t *mount, const float sensor[3], float panel[3])
{
    for (int i = 0; i < 3; ++i) {
        panel[i] = (float)mount->sign[i] * sensor[mount->axis[i] % 3u];
    }
}

static float norm3(const float v[3])
{
    return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

void heading_fit_init(heading_fit_t *fit, float field, const float center[3], float radius)
{
    memset(fit, 0, sizeof(*fit));
    fit->field = field > 0.0f ? field : 1.0f;
    fit->step = FIT_STEP * fit->field;
    if (center && radius > 0.0f && isfinite(radius)) {
        memcpy(fit->center, center, sizeof(fit->center));
        fit->radius = radius;
        fit->seeded = true;
    }
}

/* Solve the 4x4 system a x = b by Gaussian elimination with partial pivoting. */
static bool solve4(double a[4][4], double b[4], double x[4])
{
    for (int col = 0; col < 4; ++col) {
        int piv = col;
        for (int r = col + 1; r < 4; ++r) {
            if (fabs(a[r][col]) > fabs(a[piv][col])) {
                piv = r;
            }
        }
        if (fabs(a[piv][col]) < 1e-12) {
            return false;
        }
        if (piv != col) {
            for (int k = 0; k < 4; ++k) {
                const double t = a[col][k];
                a[col][k] = a[piv][k];
                a[piv][k] = t;
            }
            const double t = b[col];
            b[col] = b[piv];
            b[piv] = t;
        }
        for (int r = col + 1; r < 4; ++r) {
            const double f = a[r][col] / a[col][col];
            for (int k = col; k < 4; ++k) {
                a[r][k] -= f * a[col][k];
            }
            b[r] -= f * b[col];
        }
    }
    for (int r = 3; r >= 0; --r) {
        double s = b[r];
        for (int k = r + 1; k < 4; ++k) {
            s -= a[r][k] * x[k];
        }
        x[r] = s / a[r][r];
    }
    return true;
}

static int bin_of(const float d[3])
{
    int axis = 0;
    for (int i = 1; i < 3; ++i) {
        if (fabsf(d[i]) > fabsf(d[axis])) {
            axis = i;
        }
    }
    return axis * 2 + (d[axis] < 0.0f);
}

bool heading_fit_add(heading_fit_t *fit, const float raw[3])
{
    if (!isfinite(raw[0]) || !isfinite(raw[1]) || !isfinite(raw[2])) {
        return false;
    }
    if (fit->accepted) {
        const float *last = fit->ring[(fit->accepted - 1u) % HEADING_FIT_RING];
        const float d[3] = {raw[0] - last[0], raw[1] - last[1], raw[2] - last[2]};
        if (norm3(d) < fit->step) {
            return false;
        }
    }
    memcpy(fit->ring[fit->accepted % HEADING_FIT_RING], raw, sizeof(fit->ring[0]));
    ++fit->accepted;

    /* Row [2x 2y 2z 1] . [cx cy cz k] = x^2 + y^2 + z^2, k = r^2 - |c|^2. */
    const double row[4] = {2.0 * raw[0], 2.0 * raw[1], 2.0 * raw[2], 1.0};
    const double rhs = (double)raw[0] * raw[0] + (double)raw[1] * raw[1] + (double)raw[2] * raw[2];
    for (int i = 0; i < 4; ++i) {
        for (int k = 0; k < 4; ++k) {
            fit->ata[i][k] = fit->ata[i][k] * FIT_FORGET + row[i] * row[k];
        }
        fit->atb[i] = fit->atb[i] * FIT_FORGET + row[i] * rhs;
    }
    if (fit->accepted < 4) {
        return true;
    }
    /* Prior weight from the spread of the samples (about r^2 for a full
     * sphere, r_h^2 for a flat turn), so it scales with the field, not with
     * the offset. Directions without spread get no data and keep the prior. */
    const double n = fit->ata[3][3];
    double spread = 0.0;
    for (int i = 0; i < 3; ++i) {
        const double mean = fit->ata[i][3] / (2.0 * n);
        spread += fit->ata[i][i] / (4.0 * n) - mean * mean;
    }
    double a[4][4], b[4], x[4];
    memcpy(a, fit->ata, sizeof(a));
    memcpy(b, fit->atb, sizeof(b));
    const double lambda = FIT_PRIOR * 4.0 * (spread > 0.0 ? spread : 0.0) + 1e-9;
    for (int i = 0; i < 3; ++i) {
        a[i][i] += lambda;
        b[i] += lambda * fit->center[i];
    }
    /* A few samples from one pose say nothing; keep a saved calibration until
     * the new samples cover enough directions. */
    if ((!fit->seeded || heading_fit_ready(fit)) && solve4(a, b, x)) {
        const double r2 = x[3] + x[0] * x[0] + x[1] * x[1] + x[2] * x[2];
        if (r2 > 0.0) {
            for (int i = 0; i < 3; ++i) {
                fit->center[i] = (float)x[i];
            }
            fit->radius = (float)sqrt(r2);
        }
    }
    return true;
}

bool heading_fit_ready(const heading_fit_t *fit)
{
    if (fit->radius <= 0.0f || fit->accepted < FIT_READY_SAMPLES) {
        return false;
    }
    /* Directions of the recent samples around their mean: a flat turn of
     * more than half a circle reaches +x -x +y -y. */
    const unsigned n = fit->accepted < HEADING_FIT_RING ? fit->accepted : HEADING_FIT_RING;
    float mean[3] = {0};
    for (unsigned i = 0; i < n; ++i) {
        for (int k = 0; k < 3; ++k) {
            mean[k] += fit->ring[i][k] / (float)n;
        }
    }
    unsigned bins = 0;
    float spread = 0.0f;
    for (unsigned i = 0; i < n; ++i) {
        const float d[3] = {fit->ring[i][0] - mean[0], fit->ring[i][1] - mean[1], fit->ring[i][2] - mean[2]};
        bins |= 1u << bin_of(d);
        spread += (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / (float)n;
    }
    /* RMS distance from the mean: about the horizontal field for a flat turn,
     * the full field for a turn in every direction. Far below that the
     * samples were noise; far above, a magnet moved. */
    spread = sqrtf(spread);
    if (spread < FIT_SPREAD_MIN * fit->field || spread > FIT_SPREAD_MAX * fit->field) {
        return false;
    }
    int count = 0;
    for (int i = 0; i < HEADING_FIT_BINS; ++i) {
        count += (bins >> i) & 1u;
    }
    return count >= FIT_READY_BINS;
}

float heading_fit_correct(const heading_fit_t *fit, const float raw[3], float out[3])
{
    for (int i = 0; i < 3; ++i) {
        out[i] = raw[i] - fit->center[i];
    }
    return fit->radius > 0.0f ? norm3(out) / fit->radius : 0.0f;
}

static void cross(const float a[3], const float b[3], float out[3])
{
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

bool heading_compute(const float accel_g[3], const float mag[3], float *heading_deg)
{
    const float g = norm3(accel_g);
    if (!(g >= ACCEL_MIN_G && g <= ACCEL_MAX_G)) {
        return false;
    }
    const float down[3] = {-accel_g[0] / g, -accel_g[1] / g, -accel_g[2] / g};
    float east[3], north[3];
    cross(down, mag, east);             /* E = D x M: horizontal, mag dip drops out */
    const float e = norm3(east);
    if (!(e > 1e-6f)) {
        return false;
    }
    for (int i = 0; i < 3; ++i) {
        east[i] /= e;
    }
    cross(east, down, north);           /* N = E x D, unit length */

    /* The user faces the horizontal direction square to the panel's x axis:
     * the top edge when flat, the back of the board when upright, unchanged by
     * roll. Undefined only when the x axis points straight up or down. */
    const float up[3] = {-down[0], -down[1], -down[2]}, xaxis[3] = {1.0f, 0.0f, 0.0f};
    float face[3];
    cross(up, xaxis, face);
    const float fe = face[0] * east[0] + face[1] * east[1] + face[2] * east[2];
    const float fn = face[0] * north[0] + face[1] * north[1] + face[2] * north[2];
    if (sqrtf(fe * fe + fn * fn) < HORIZONTAL_MIN) {
        return false;
    }
    float h = atan2f(fe, fn) * RAD2DEG;
    if (h < 0.0f) {
        h += 360.0f;
    }
    *heading_deg = h >= 360.0f ? 0.0f : h;
    return true;
}

float heading_filter_update(heading_filter_t *f, float heading_deg, float dt_s, float tau_s)
{
    const float s = sinf(heading_deg * DEG2RAD), c = cosf(heading_deg * DEG2RAD);
    if (!f->init || tau_s <= 0.0f) {
        f->s = s;
        f->c = c;
        f->init = true;
    } else {
        const float k = dt_s <= 0.0f ? 0.0f : 1.0f - expf(-dt_s / tau_s);
        f->s += (s - f->s) * k;
        f->c += (c - f->c) * k;
    }
    float h = atan2f(f->s, f->c) * RAD2DEG;
    if (h < 0.0f) {
        h += 360.0f;
    }
    return h >= 360.0f ? 0.0f : h;
}

float heading_diff(float a_deg, float b_deg)
{
    float d = fmodf(a_deg - b_deg, 360.0f);
    if (d <= -180.0f) {
        d += 360.0f;
    } else if (d > 180.0f) {
        d -= 360.0f;
    }
    return d;
}
