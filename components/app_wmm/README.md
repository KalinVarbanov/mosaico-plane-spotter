# app_wmm

Portable World Magnetic Model 2025 (NOAA/NCEI, public domain): the magnetic
field and the **declination** at a point, so Plane Spotter can show compass
headings in degrees true. C99 + libm, no allocation, no state, no IDF.

## Usage

```c
const float year = wmm_year_from_date(__DATE__);            /* e.g. 2026.92 */
const float decl = wmm_declination(42.70, 23.32, 0.6, year); /* +5.7 deg (east) */
const float true_hdg = magnetic_hdg + decl;
```

- `wmm_field()`: declination, inclination, X/Y/Z, H, F (degrees, nT) at a
  geodetic latitude/longitude (WGS-84), height above the ellipsoid (km) and
  decimal year. Thread-safe (no state); about 90 terms, cheap enough to call
  on every location change.
- Valid 2025.0..2030.0 (`wmm_valid_from/to()`); years outside are clamped.
  Latitude is clamped to ±89.999° (the model is singular at the poles).
- `wmm_year_from_date()`: decimal year from a `__DATE__` string. The
  declination changes about 0.1°/year, so the build date is good enough on a
  device without a clock.

## Data

`data/WMM2025.COF` and `data/WMM2025_TestValues.txt` come from NOAA's
WMM2025COF.zip. `wmm_coeffs.h` is generated; regenerate after replacing the
COF (WMM2030 in December 2029), from the project folder:

```
python components/app_wmm/tools/gen_wmm.py components/app_wmm/data/WMM2025.COF
```

## Test

```
gcc -O2 -Wall -Wextra -Icomponents/app_wmm/include components/app_wmm/app_wmm.c components/app_wmm/test/test_app_wmm.c -lm -o build-test/test_app_wmm.exe; ./build-test/test_app_wmm.exe components/app_wmm/data/WMM2025_TestValues.txt
```

Checks all 100 official test points (declination and inclination within
0.005°, the rounding of the file; X/Y/Z within 1 nT), Sofia, clamping and date
parsing.
