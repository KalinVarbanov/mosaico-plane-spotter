# app_traffic

Portable aircraft table and traffic simulator for Plane Spotter: C99 + libm,
no IDF, no allocation after init. Depends on `app_geo`.

## Aircraft table (`app_traffic.h`)

| Item | Notes |
| --- | --- |
| `traffic_t` | Fixed table of `TRAFFIC_MAX` (256) aircraft plus an instance-owned sort buffer, so no large arrays live on task stacks. Embed it in the owner. |
| `traffic_update` | Merge one `traffic_report_t` by ICAO address (insert or refresh). Appends a trail sample every `TRAFFIC_TRAIL_PERIOD_S` (4 s) into a `TRAFFIC_TRAIL_LEN` (24) ring. |
| `traffic_advance` | Dead-reckon every airborne aircraft by `dt` between reports. |
| `traffic_expire` | Drop aircraft not reported for the given age (the UI uses 60 s). |
| `traffic_find`, `traffic_by_distance` | Lookup by ICAO, and the table sorted by distance from the observer. |
| `traffic_is_emergency` | Squawk 7500 / 7600 / 7700. |
| `traffic_route_progress` | Fraction flown between origin and destination (great circle). Routes carry codes and city names. |
| `traffic_airline_name`, `traffic_type_name` | Small built-in tables: ICAO airline prefix of a callsign → name, ICAO type designator → model. `NULL` when unknown. |

Units follow `app_geo`: NM, kt, ft, fpm, degrees true.

Threading: single owner. The UI controller calls everything on the GSP render
task. A live feed on another task must hand reports over (mailbox, planned in
`app_feed`), never call `traffic_update` directly.

## Simulator (`traffic_sim.h`)

Deterministic traffic around the observer for the PC simulator, store images
and the device demo until the live feed exists. Same seed → same scenario.

- Real airports table (`traffic_airports()`); the first entries carry runway
  headings that the radar draws on the map.
- Default scenario (seed 0) near Sofia: 4 departures and 4 arrivals at LBSF,
  18 overflights at cruise, helicopter LZHAB and taxiing LZB471. Aircraft that
  leave the area are replaced.
- `traffic_sim_step` moves the scene; `traffic_sim_emit` produces reports the
  way a feed would (every 2 s in the UI); `traffic_sim_emergency` sets a 7700.

## Host test (from the project folder)

```powershell
gcc -O2 -Wall -Wextra -Icomponents/app_geo/include -Icomponents/app_traffic/include components/app_geo/app_geo.c components/app_traffic/app_traffic.c components/app_traffic/traffic_sim.c components/app_traffic/test/test_app_traffic.c -lm -o build-test/test_app_traffic.exe; ./build-test/test_app_traffic.exe
```

Covers merge, trails, expiry, sorting, emergencies, route progress, name
lookups and one simulated hour without table overflow.
