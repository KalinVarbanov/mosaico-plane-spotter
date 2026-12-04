// SPDX-License-Identifier: Apache-2.0
/* Host test for app_heading. Build and run from the project folder:
 *   gcc -O2 -Wall -Wextra -Icomponents/app_heading/include components/app_heading/app_heading.c \
 *       components/app_heading/test/test_app_heading.c -lm -o build-test/test_app_heading.exe
 */
#include <math.h>
#include <stdio.h>

#include "app_heading.h"

#define D2R 0.017453292f

static int failures;

static void near(const char *what, float got, float want, float tol)
{
    const int ok = fabsf(got - want) <= tol;
    printf("%-4s %-44s got %9.3f want %9.3f (±%g)\n", ok ? "ok" : "FAIL", what, got, want, tol);
    failures += !ok;
}

static void check(const char *what, int ok)
{
    printf("%-4s %s\n", ok ? "ok" : "FAIL", what);
    failures += !ok;
}

static float dot(const float a[3], const float b[3])
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* Rotate v about unit axis k by angle a (Rodrigues). */
static void rot(float v[3], const float k[3], float a)
{
    const float c = cosf(a), s = sinf(a), d = dot(k, v);
    const float x[3] = {k[1] * v[2] - k[2] * v[1], k[2] * v[0] - k[0] * v[2], k[0] * v[1] - k[1] * v[0]};
    for (int i = 0; i < 3; ++i) {
        v[i] = v[i] * c + x[i] * s + k[i] * d * (1.0f - c);
    }
}

/* Panel pose in NED: facing heading h, tilted back by pitch p (0 flat face up,
 * 90 upright facing the user), first rolled by r about the panel y axis. Writes the
 * accelerometer (g, up) and field readings the panel would see. */
static void pose(float h_deg, float p_deg, float r_deg, const float offset[3], float accel[3], float mag[3])
{
    const float h = h_deg * D2R;
    float x[3] = {-sinf(h), cosf(h), 0.0f};
    float y[3] = {cosf(h), sinf(h), 0.0f};
    float z[3] = {0.0f, 0.0f, -1.0f};
    rot(x, y, r_deg * D2R);         /* roll while flat, then tilt about the rolled x axis */
    rot(z, y, r_deg * D2R);
    rot(y, x, p_deg * D2R);
    rot(z, x, p_deg * D2R);
    const float up[3] = {0.0f, 0.0f, -1.0f};
    const float inc = 59.0f * D2R, b = 48.0f;          /* Sofia: dip about 59 deg, 48 uT */
    const float field[3] = {b * cosf(inc), 0.0f, b * sinf(inc)};
    accel[0] = dot(up, x);
    accel[1] = dot(up, y);
    accel[2] = dot(up, z);
    mag[0] = dot(field, x) + offset[0];
    mag[1] = dot(field, y) + offset[1];
    mag[2] = dot(field, z) + offset[2];
}

static float heading_at(float h, float p, float r)
{
    static const float none[3] = {0};
    float a[3], m[3], out = -1.0f;
    pose(h, p, r, none, a, m);
    return heading_compute(a, m, &out) ? out : -1.0f;
}

int main(void)
{
    /* Heading straight from ideal sensors. */
    near("flat north", heading_at(0, 0, 0), 0.0f, 0.01f);
    near("flat east", heading_at(90, 0, 0), 90.0f, 0.01f);
    near("flat 237", heading_at(237, 0, 0), 237.0f, 0.01f);
    near("tilted 40 back, 120", heading_at(120, 40, 0), 120.0f, 0.01f);
    near("upright facing user, 300", heading_at(300, 90, 0), 300.0f, 0.01f);
    near("leaning past upright (110), 45", heading_at(45, 110, 0), 45.0f, 0.01f);
    near("flat rolled 25, 200", heading_at(200, 0, 25), 200.0f, 0.5f);
    near("tilted 60 rolled -20, 10", heading_at(10, 60, -20), 10.0f, 0.5f);

    /* Degenerate inputs. */
    float out;
    const float freefall[3] = {0.0f, 0.1f, 0.0f}, m1[3] = {20, 0, -40};
    check("free fall rejected", !heading_compute(freefall, m1, &out));
    const float a_up[3] = {0, 0, 1.0f}, m_down[3] = {0, 0, -48.0f};
    check("field along gravity rejected", !heading_compute(a_up, m_down, &out));

    /* Mount mapping. */
    const heading_mount_t mount = {.axis = {1, 0, 2}, .sign = {-1, 1, -1}};
    const float s[3] = {1, 2, 3};
    float p[3];
    heading_mount_apply(&mount, s, p);
    check("mount apply", p[0] == -2 && p[1] == 1 && p[2] == -3);

    /* Hard-iron fit: board turned flat a full circle, then tilted poses. */
    const float offset[3] = {-31.0f, 55.0f, 120.0f};
    heading_fit_t fit;
    heading_fit_init(&fit, 48.0f, NULL, 0.0f);
    float a[3], m[3];
    for (int i = 0; i < 72; ++i) {
        pose((float)i * 5.0f, 0, 0, offset, a, m);
        (void)heading_fit_add(&fit, m);
    }
    near("flat turn: centre x", fit.center[0], offset[0], 1.5f);
    near("flat turn: centre y", fit.center[1], offset[1], 1.5f);
    check("flat turn: ready (4 directions)", heading_fit_ready(&fit));
    {
        float c[3];
        pose(150, 0, 0, offset, a, m);
        (void)heading_fit_correct(&fit, m, c);
        float h = 0;
        check("flat turn: heading valid", heading_compute(a, c, &h));
        near("flat turn: flat heading 150", h, 150.0f, 2.0f);
    }
    for (int k = 0; k < 3; ++k) {
        for (int i = 0; i < 24; ++i) {
            pose((float)i * 15.0f, 30.0f + 30.0f * (float)k, (float)(k * 20 - 20), offset, a, m);
            (void)heading_fit_add(&fit, m);
        }
    }
    near("tilted turns: centre x", fit.center[0], offset[0], 1.0f);
    near("tilted turns: centre y", fit.center[1], offset[1], 1.0f);
    near("tilted turns: centre z", fit.center[2], offset[2], 2.0f);
    near("tilted turns: radius", fit.radius, 48.0f, 1.0f);
    check("tilted turns: ready", heading_fit_ready(&fit));
    float worst = 0.0f;
    for (int h = 0; h < 360; h += 10) {
        for (int pt = 0; pt <= 90; pt += 30) {
            float c[3], got;
            pose((float)h, (float)pt, 0, offset, a, m);
            const float ratio = heading_fit_correct(&fit, m, c);
            if (heading_compute(a, c, &got)) {
                const float e = fabsf(heading_diff(got, (float)h));
                worst = e > worst ? e : worst;
            }
            if (h == 0 && pt == 0) {
                near("field ratio after fit", ratio, 1.0f, 0.03f);
            }
        }
    }
    near("worst heading error after fit (deg)", worst, 0.0f, 2.0f);

    /* Holding still adds nothing (no new directions). */
    const unsigned before = fit.accepted;
    pose(90, 0, 0, offset, a, m);
    (void)heading_fit_add(&fit, m);
    (void)heading_fit_add(&fit, m);
    check("still samples ignored", fit.accepted <= before + 1);

    /* A saved calibration is used at once. */
    heading_fit_t saved;
    heading_fit_init(&saved, 48.0f, offset, 48.0f);
    {
        float c[3], got = -1;
        pose(75, 0, 0, offset, a, m);
        (void)heading_fit_correct(&saved, m, c);
        heading_compute(a, c, &got);
        near("saved calibration heading 75", got, 75.0f, 0.1f);
        /* A small wiggle (60 deg) must not move a saved centre. */
        for (int i = 0; i <= 12; ++i) {
            pose(75.0f + (float)i * 5.0f, 10.0f, 0, offset, a, m);
            (void)heading_fit_add(&saved, m);
        }
        near("saved centre kept during a wiggle (x)", saved.center[0], offset[0], 0.01f);
        near("saved centre kept during a wiggle (z)", saved.center[2], offset[2], 0.01f);
    }

    /* Noisy sensor (about 2 % of the field), flat turns only. */
    {
        heading_fit_t nf;
        heading_fit_init(&nf, 48.0f, NULL, 0.0f);
        unsigned seed = 12345u;
        float worst_noisy = 0.0f;
        for (int i = 0; i < 720; ++i) {
            pose((float)i * 1.0f, 0, 0, offset, a, m);
            for (int k = 0; k < 3; ++k) {
                seed = seed * 1103515245u + 12345u;
                m[k] += ((float)((seed >> 16) & 0x7fff) / 32767.0f - 0.5f) * 2.0f;
            }
            (void)heading_fit_add(&nf, m);
            float c[3], got;
            heading_fit_correct(&nf, m, c);
            if (i >= 360 && heading_compute(a, c, &got)) {
                const float e = fabsf(heading_diff(got, (float)(i % 360)));
                worst_noisy = e > worst_noisy ? e : worst_noisy;
            }
        }
        check("noisy flat turn: ready", heading_fit_ready(&nf));
        near("noisy flat turn: worst error, 2nd turn", worst_noisy, 0.0f, 4.0f);
    }

    /* Board at rest, +/-5 noise on a 600 offset (seen on the device): the
     * noise must never pass for a calibration. */
    {
        heading_fit_t still;
        heading_fit_init(&still, 48.0f, NULL, 0.0f);
        const float big[3] = {-568.0f, 232.0f, -155.0f};
        unsigned seed = 777u;
        bool ever_ready = false;
        for (int i = 0; i < 3000; ++i) {
            pose(70.0f, 0, 0, big, a, m);
            for (int k = 0; k < 3; ++k) {
                seed = seed * 1103515245u + 12345u;
                m[k] += ((float)((seed >> 16) & 0x7fff) / 32767.0f - 0.5f) * 10.0f;
            }
            (void)heading_fit_add(&still, m);
            ever_ready |= heading_fit_ready(&still);
        }
        check("noise at rest never calibrates", !ever_ready);
    }

    /* Filter wraps across north. */
    heading_filter_t f = {0};
    near("filter first value", heading_filter_update(&f, 350.0f, 0.1f, 0.5f), 350.0f, 0.01f);
    float v = 0;
    for (int i = 0; i < 50; ++i) {
        v = heading_filter_update(&f, 10.0f, 0.1f, 0.5f);
    }
    near("filter settles across 0", heading_diff(v, 10.0f), 0.0f, 0.1f);
    near("diff 350-10", heading_diff(350, 10), -20.0f, 0.001f);
    near("diff 10-350", heading_diff(10, 350), 20.0f, 0.001f);
    near("diff 180", heading_diff(270, 90), 180.0f, 0.001f);

    printf("%s (%d failures)\n", failures ? "FAILED" : "ALL OK", failures);
    return failures != 0;
}
