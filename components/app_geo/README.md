# app_geo

Portable flight geometry for Plane Spotter: C99 + libm, single precision, no
state, no allocation. Used by the UI controller on the device and by the PC
simulator, so both compute identical positions.

Units: NM, kt, ft, fpm, degrees true (0..360), metres only for observer
elevation and accuracy.

| Function | Notes |
| --- | --- |
| `geo_origin_init` | Observer; caches `cos(lat)` for the projection. |
| `geo_enu_nm`, `geo_dist_brg` | Local flat projection around the observer. Within 1 % of the great circle at 100 NM, enough for a 250 NM scope. Handles the antimeridian. |
| `geo_gc_nm`, `geo_gc_brg` | Haversine distance and initial bearing, for route progress. |
| `geo_dead_reckon` | Moves a position by speed and track; mid-latitude step. Call with the frame or poll interval (seconds, negative allowed). |
| `geo_elevation_deg` | Angle above the horizon with earth curvature and standard optical refraction (effective radius 7/6). |
| `geo_cpa` | Closest point of approach of a straight track; `false` if not moving. |
| `geo_clock_position` | 1..12 relative to the direction the user faces. |
| `geo_alt_color` | RGB888 altitude colour; stops match the design mockup. |

Single-precision positions resolve about 0.5 m at mid latitudes. All functions
are reentrant and may be called from any task.

Host test (from the project folder):

```powershell
gcc -O2 -Wall -Wextra -Icomponents/app_geo/include components/app_geo/app_geo.c components/app_geo/test/test_app_geo.c -lm -o build-test/test_app_geo.exe; ./build-test/test_app_geo.exe
```

Reference values in the test come from double-precision formulas, not from this code.
