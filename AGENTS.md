# Plane Spotter: agent notes

Live radar of the aircraft around the user, for aviation enthusiasts and
spotters. Read the owning component and its README before editing. Keep `main`
as the device composition root and every `app_*` component without IDF,
FreeRTOS or BSP includes portable between device and PC.

Design baseline (confirmed by the user): `C:/WORKS/Mosaico/design/plane-spotter-prototype.html`.
Product rules that are not negotiable:

- Dark scope style; **aviation units only** (NM, ft / FL, kt, fpm, degrees true).
- Location is **automatic**: Shared information `home_lat`/`home_lon` override →
  Wi-Fi positioning (BeaconDB) → IP geolocation → last good fix in NVS.
  Re-locate only when the Wi-Fi network (router BSSID) changes.
- Data: adsb.lol `v2/lat/{lat}/lon/{lon}/dist/{nm}` every 5 s (it answers 429
  to a 2 s cadence; honour `Retry-After`), fallback adsb.fi open data
  `api/v3/lat/{lat}/lon/{lon}/dist/{nm}` (same format, max 1 req/s).
  airplanes.live refuses anonymous clients (403). Routes from adsbdb.com for
  the selected aircraft only, checked for plausibility against the aircraft
  position. Show attribution in Settings.
  All sources are non-commercial; do not add Flightradar24/FlightAware scraping.

## Components

| Component | Role | Portable |
| --- | --- | --- |
| `app_geo` | Flight geometry: projection, distance/bearing, dead reckoning, elevation, CPA, clock position, altitude colours. Host test in `test/`. | yes |
| `app_traffic` | Aircraft table (merge, trails, dead reckoning, expiry, distance sort) and the deterministic traffic simulator. Host test in `test/`. | yes |
| `app_plane_spotter` | GSP controller, radar renderer (`ps_radar.c`), scene generator `tools/gen_scene.py`, PC adapter `host/`. | yes |
| `app_codec` | Decoders/encoders for adsb.lol / adsb.fi, adsbdb, BeaconDB; traffic source back-off. Host test in `test/`. | yes |
| `app_net` | Wi-Fi station (`WIFI_STORAGE_RAM`, reconnect), scan, HTTPS client. | device |
| `app_locate` | Shared info override, NVS fix cache, BeaconDB Wi-Fi / IP positioning. | device |
| `app_feed` | Data task: Wi-Fi → locate → traffic and routes; implements `ps_platform_t`. | device |
| `app_heading` | Compass math: mounting, hard-iron sphere fit, tilt-compensated heading, filter. Host test in `test/`. | yes |
| `app_wmm` | World Magnetic Model 2025: declination (and field) at a point; coefficients generated from NOAA's COF by `tools/gen_wmm.py`. Host test against the official test values. | yes |
| `app_compass` | BMM150 + BMI270 compass task, motor, AI button, NVS calibration; implements `ps_sensors_t`. | device |
| `app_display` | BSP display + touch for GSP (template). | device |
| `app_config` | Read-only Vibe Mode shared information (template). | device |
| `main` | Composition root. | device |

Compass headings are shown true (`°T`): `app_wmm` (WMM2025) adds the
declination at the observer; `°M` only until a location is known. The model is
valid 2025.0..2030.0: replace `data/WMM*.COF` and rerun `tools/gen_wmm.py` for
WMM2030.

Dependency direction: `main → app_plane_spotter → {app_traffic → app_geo, app_wmm}`,
`main → app_feed → {app_plane_spotter, app_locate, app_net, app_codec}`,
`app_locate → {app_net, app_codec}`, `app_net → app_config`, `app_codec → app_traffic`,
`main → app_compass → {app_plane_spotter, app_heading}`, `main → app_display`. `app_feed` implements the controller's `ps_platform_t`
hooks and `app_compass` the `ps_sensors_t` hooks; the controller only polls
them and never includes device code.

## Rules carried from the template

- Wi-Fi and other shared values only through `mosaico_shared_get()` /
  `app_config_load_wifi()`; keep credentials in RAM, never log, show or write
  them back; clear temporary buffers. The PC backend uses env vars instead
  (`PS_SIM_*`, see `components/app_plane_spotter/host/platform_pc.c`).
- Recovery stays reachable: on init failure log and `return`, never abort.
- Regenerate the scene with `python components/app_plane_spotter/tools/gen_scene.py`
  and check `gspc diagnose` returns `[]`; commit script and output together.
- Device operations only through the workspace `mosaico.py`.
