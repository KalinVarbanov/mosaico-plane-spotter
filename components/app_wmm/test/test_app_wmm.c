// SPDX-License-Identifier: Apache-2.0
/* Host test for app_wmm against the official WMM2025 test values. Build and run
 * from the project folder:
 *   gcc -O2 -Wall -Wextra -Icomponents/app_wmm/include components/app_wmm/app_wmm.c \
 *       components/app_wmm/test/test_app_wmm.c -lm -o build-test/test_app_wmm.exe
 *   ./build-test/test_app_wmm.exe components/app_wmm/data/WMM2025_TestValues.txt
 */
#include <math.h>
#include <stdio.h>

#include "app_wmm.h"

static int failures;

static void check(const char *what, int ok)
{
    if (!ok) {
        printf("FAIL %s\n", what);
    }
    failures += !ok;
}

int main(int argc, char **argv)
{
    FILE *f = argc > 1 ? fopen(argv[1], "r") : NULL;
    check("test values file", f != NULL);
    char line[512];
    int rows = 0;
    float worst_d = 0, worst_i = 0, worst_nt = 0;
    while (f && fgets(line, sizeof(line), f)) {
        double yr, alt, lat, lon, d, i, h, x, y, z, ff;
        if (line[0] == '#' ||
            sscanf(line, "%lf %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf", &yr, &alt, &lat, &lon, &d, &i, &h, &x, &y, &z, &ff) != 11) {
            continue;
        }
        wmm_field_t w;
        check("field computed", wmm_field(lat, lon, alt, (float)yr, &w));
        const float ed = fabsf((float)d - w.declination), ei = fabsf((float)i - w.inclination);
        const float en = fmaxf(fmaxf(fabsf((float)x - w.x), fabsf((float)y - w.y)), fabsf((float)z - w.z));
        worst_d = fmaxf(worst_d, ed);
        worst_i = fmaxf(worst_i, ei);
        worst_nt = fmaxf(worst_nt, en);
        if (ed > 0.01f || en > 1.0f) {
            printf("FAIL %.1f %.0f km %.0f %.0f: D %.2f want %.2f, X %.1f Y %.1f Z %.1f want %.1f %.1f %.1f\n", yr, alt,
                   lat, lon, w.declination, d, w.x, w.y, w.z, x, y, z);
            ++failures;
        }
        ++rows;
    }
    printf("%d test points, worst |dD| %.4f deg, |dI| %.4f deg, |dXYZ| %.2f nT\n", rows, worst_d, worst_i, worst_nt);
    check("all test points read", rows >= 12);

    /* Sofia, 2026.9: declination about +6 deg east (WMM2025). */
    const float sofia = wmm_declination(42.70, 23.32, 0.6, 2026.9f);
    printf("Sofia 2026.9 declination %.2f deg\n", sofia);
    check("Sofia declination plausible", sofia > 5.0f && sofia < 7.5f);
    check("bad input gives 0", wmm_declination(NAN, 0, 0, 2026) == 0.0f);
    check("year clamped", wmm_declination(42.7, 23.3, 0, 2040) == wmm_declination(42.7, 23.3, 0, 2030));
    check("date Dec  4 2026", fabsf(wmm_year_from_date("Dec  4 2026") - (2026.0f + 337.5f / 365.0f)) < 1e-4f);
    check("date Jan 10 2028 (leap)", fabsf(wmm_year_from_date("Jan 10 2028") - (2028.0f + 9.5f / 366.0f)) < 1e-4f);
    check("date Mar  1 2028 (leap)", fabsf(wmm_year_from_date("Mar  1 2028") - (2028.0f + 60.5f / 366.0f)) < 1e-4f);
    check("bad date", wmm_year_from_date("Foo  1 2026") == 0.0f && wmm_year_from_date("x") == 0.0f);
    printf("%s (%d failures)\n", failures ? "FAILED" : "ALL OK", failures);
    return failures != 0;
}
