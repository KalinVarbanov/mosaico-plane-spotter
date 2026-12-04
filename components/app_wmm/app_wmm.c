// SPDX-License-Identifier: Apache-2.0
#include "app_wmm.h"

#include <math.h>
#include <string.h>

#include "wmm_coeffs.h"

#define WMM_SPAN_YEARS  5.0f
#define A_KM            6378.137        /* WGS-84 semi-major axis */
#define F_WGS84         (1.0 / 298.257223563)
#define RE_KM           6371.2          /* geomagnetic reference radius */
#define LAT_LIMIT       89.999
#define D2R             0.017453292519943295
#define R2D             57.29577951308232

float wmm_valid_from(void)
{
    return WMM_EPOCH;
}

float wmm_valid_to(void)
{
    return WMM_EPOCH + WMM_SPAN_YEARS;
}

/* Schmidt factor turning the Gauss-normalized P(n,m) of the recursion below
 * into Schmidt semi-normalized ones (as in the NOAA geomag code):
 * S(n,0) = S(n-1,0) (2n-1)/n, S(n,m) = S(n,m-1) sqrt((n-m+1) j / (n+m)),
 * j = 2 for m = 1, else 1. */
static double schmidt(int n, int m)
{
    double s = 1.0;
    for (int k = 1; k <= n; ++k) {
        s *= (2.0 * k - 1.0) / k;
    }
    for (int k = 1; k <= m; ++k) {
        s *= sqrt((double)(n - k + 1) * (k == 1 ? 2.0 : 1.0) / (double)(n + k));
    }
    return s;
}

bool wmm_field(double lat_deg, double lon_deg, double height_km, float year, wmm_field_t *out)
{
    if (!out || !isfinite(lat_deg) || !isfinite(lon_deg) || !isfinite(height_km) || !isfinite(year)) {
        return false;
    }
    lat_deg = lat_deg > LAT_LIMIT ? LAT_LIMIT : lat_deg < -LAT_LIMIT ? -LAT_LIMIT : lat_deg;
    const double t = (double)(year < wmm_valid_from() ? wmm_valid_from()
                              : year > wmm_valid_to() ? wmm_valid_to() : year) - WMM_EPOCH;

    /* Geodetic to geocentric spherical. */
    const double phi = lat_deg * D2R, lam = lon_deg * D2R;
    const double e2 = F_WGS84 * (2.0 - F_WGS84);
    const double sp = sin(phi), cp = cos(phi);
    const double rc = A_KM / sqrt(1.0 - e2 * sp * sp);
    const double p = (rc + height_km) * cp, zc = (rc * (1.0 - e2) + height_km) * sp;
    const double r = sqrt(p * p + zc * zc);
    const double phig = asin(zc / r);
    const double ct = sin(phig), st = cos(phig);    /* cos and sin of the geocentric colatitude */

    /* Sum over degree n and order m. For each m the Gauss-normalized P(n,m)
     * and dP/dtheta come from a three-term recursion in n, so no tables. */
    double bx = 0.0, by = 0.0, bz = 0.0;
    double pmm = 1.0, dpmm = 0.0;
    for (int m = 0; m <= WMM_NMAX; ++m) {
        if (m > 0) {
            const double np = st * pmm, ndp = st * dpmm + ct * pmm;
            pmm = np;
            dpmm = ndp;
        }
        const double cm = cos(m * lam), sm = sin(m * lam);
        double p1 = pmm, dp1 = dpmm, p2 = 0.0, dp2 = 0.0;
        for (int n = m; n <= WMM_NMAX; ++n) {
            double pn, dpn;
            if (n == m) {
                pn = pmm;
                dpn = dpmm;
            } else {
                const double k = n > 1 ? ((double)((n - 1) * (n - 1) - m * m)) / ((2.0 * n - 1.0) * (2.0 * n - 3.0)) : 0.0;
                pn = ct * p1 - k * p2;
                dpn = ct * dp1 - st * p1 - k * dp2;
                p2 = p1;
                dp2 = dp1;
                p1 = pn;
                dp1 = dpn;
            }
            if (n == 0) {
                continue;
            }
            const float *c = WMM_COEFFS[n * (n + 1) / 2 - 1 + m];
            const double s = schmidt(n, m);
            const double g = ((double)c[0] + t * (double)c[2]) * s, h = ((double)c[1] + t * (double)c[3]) * s;
            const double ar = pow(RE_KM / r, n + 2);
            const double gh = g * cm + h * sm;
            bx += ar * gh * dpn;
            by += ar * m * (g * sm - h * cm) * pn;
            bz -= ar * (n + 1) * gh * pn;
        }
    }
    by /= st;

    /* Rotate north/down from the geocentric to the geodetic frame. */
    const double psi = phig - phi;
    const double x = bx * cos(psi) - bz * sin(psi), z = bx * sin(psi) + bz * cos(psi);
    const double h = sqrt(x * x + by * by);
    out->x = (float)x;
    out->y = (float)by;
    out->z = (float)z;
    out->h = (float)h;
    out->f = (float)sqrt(h * h + z * z);
    out->declination = (float)(atan2(by, x) * R2D);
    out->inclination = (float)(atan2(z, h) * R2D);
    return true;
}

float wmm_declination(double lat_deg, double lon_deg, double height_km, float year)
{
    wmm_field_t f;
    return wmm_field(lat_deg, lon_deg, height_km, year, &f) ? f.declination : 0.0f;
}

float wmm_year_from_date(const char *date)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    static const int start[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    if (!date || strlen(date) < 11) {
        return 0.0f;
    }
    int month = -1;
    for (int i = 0; i < 12; ++i) {
        if (strncmp(date, months + 3 * i, 3) == 0) {
            month = i;
        }
    }
    const int day = (date[4] == ' ' ? 0 : date[4] - '0') * 10 + (date[5] - '0');
    int year = 0;
    for (int i = 7; i < 11; ++i) {
        if (date[i] < '0' || date[i] > '9') {
            return 0.0f;
        }
        year = year * 10 + (date[i] - '0');
    }
    if (month < 0 || day < 1 || day > 31) {
        return 0.0f;
    }
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    const int doy = start[month] + day - 1 + (leap && month > 1);
    return (float)year + ((float)doy + 0.5f) / (leap ? 366.0f : 365.0f);
}
