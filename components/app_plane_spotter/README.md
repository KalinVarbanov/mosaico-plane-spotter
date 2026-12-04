# app_plane_spotter

Portable GSP UI controller of Plane Spotter: scene `ui/main.json` (generated
by `tools/gen_scene.py`), radar renderer `ps_radar.c`, and the PC simulator
adapter in `host/`. No IDF, FreeRTOS or BSP includes. Depends on `esp-gsp`,
`app_traffic` (public: the hook types use its reports and routes) and
`app_geo` (private).

## Current scope

- Full-screen radar canvas drawn by `ps_radar_render()`. A background layer
  (dot grid, dashed range rings at a "nice" step near range/4 with labels,
  compass ticks and N/E/S/W, runways of nearby airports, home marker) is baked
  into RGB565 and re-baked only when range or location change.
- Aircraft on top every frame (100 ms timer): pre-rotated glyphs in 36 steps
  with a dark halo (airliner and helicopter), coloured by altitude
  (`geo_alt_color`), short trail, pulsing ring for squawk 7500/7600/7700.
- Datablocks `CALLSIGN` / `FL` + climb/descent arrow + GS/10 (`GND` on the
  ground), placed in the first free of four quadrants, avoiding the HUD, the
  home marker and earlier labels. Above 40 aircraft only emergencies get labels.
- Traffic: `app_traffic` table fed by the platform hooks (device: `app_feed`,
  live) or the built-in simulator (`demo_traffic`, the radar shows SIM); dead
  reckoning between reports, expiry after 60 s. The corner label shows the
  feed state: SIM, CONNECTING…, LIVE, NO WI-FI, OFFLINE.
- Locating screen (from the confirmed mockup): full-screen steps Wi-Fi
  connect / Scan networks / Wi-Fi position / IP fallback / Traffic feed with
  ✓ / ✕ / — and a short result, shown while the platform reports
  `locating`; it covers every control. Settings › Location is a button
  ("tap to locate again") that calls the platform's `relocate`.
- Routes: when the selected aircraft has a callsign but no route, the
  controller asks the platform once per callsign; the answer is attached to
  every aircraft with that callsign only if `traffic_route_plausible()` (the
  aircraft lies near the great circle between the airports). Otherwise the
  sheet shows "Route unknown".
- Selection: tap an aircraft (nearest within 30 px; pointer observer, so
  buttons keep their own callbacks). The scope centre moves up to y = 160 and
  the bottom sheet opens: callsign, type, squawk badge for emergencies,
  "Airline · REG · Model", route with progress (or "no route filed") and
  ALT / GS / V/S / DIST, updated every frame with setters only on change.
  ‹ › step through aircraft by distance. Tap empty map or drag the sheet down
  to close; the sheet also closes when the aircraft expires. The selected
  aircraft gets a ring, the full trail and always a datablock.
- Details page: swipe up or tap on the sheet (not on ‹ ›); back button or a
  downward drag closes it. Fits 480 px without scrolling: callsign, type,
  airline · model, route with flown / left distance and a time-to-go
  estimate, the look-up box and ALT / GS / V/S / TRACK / DIST / BRG / SQUAWK /
  REG, plus the data source. While it is open, controls underneath ignore
  events.
- Look-up dial: second canvas (`dial`, 132 px) drawn by
  `ps_radar_dial_render()`: rim = horizon, rings at 30° and 60°, centre =
  overhead, aircraft glyph on its bearing with a dashed sight line, grey on the
  rim when below the horizon. With it: clock position, elevation (earth
  curvature + refraction) and closest approach. Bearings are relative to north
  until `app_compass` supplies the facing direction (`facing_deg`).
- Range pill: − / + through 2, 5, 10, 25, 50, 100, 150, 250 NM.
- Status line: aircraft in range, feed state, location source and accuracy.

- Bottom bar (☰ list, ⚙ settings), hidden while the sheet is open.
- Nearby list: bar button or a left swipe on the radar. GSP `list` with the
  `ac_row` template (altitude swatch, callsign, "TYPE · FROM → TO · Airline",
  distance, altitude); the row button's CALL carries `event->item`. A snapshot
  of the visible aircraft, nearest first, is taken on open and every 2 s;
  tapping a row selects that aircraft and returns to the radar.
- Settings: range (slider, same steps as the pill), "show above" (GND..FL350
  in 1000 ft steps), labels (all / selected / off), aircraft on the ground
  (show / hide), location source and coordinates, data attribution, version.
  The filters apply to the radar, the list and ‹ ›; the selected aircraft and
  emergencies are always shown. "Map up" and the overhead alert come with the
  compass and motor adapters.
- While a page or the details are open, controls underneath ignore events.

Next: locating screen.

Font: canvas text uses JetBrains Mono Bold (OFL, `ui/fonts/JetBrainsMono-OFL.txt`)
rasterised into `ps_font_data.h` by `tools/gen_font.py` (needs Pillow):

```powershell
python components/app_plane_spotter/tools/gen_font.py
```

## API and threading

```c
const app_plane_spotter_config_t cfg = {
    .settings = {.range_nm = 25.0f, .labels = PS_LABELS_ALL},
    .demo_traffic = true,
    .version = "1.0.0",
    .settings_changed = save_settings,  /* optional: persist (main uses NVS) */
};
app_plane_spotter_handle_t ps;
app_plane_spotter_create(ui, &cfg, &ps);          /* after esp_gsp_esp_lcd_start */
app_plane_spotter_set_location(ps, &(ps_location_t){
    .lat_deg = 42.6977f, .lon_deg = 23.3219f, .accuracy_m = 35.0f, .source = PS_LOC_WIFI});
```

With live data, pass `.platform = hooks` (and `.demo_traffic = false`)
instead of calling `set_location`; the platform supplies the fix.

### Platform hooks (`ps_platform_t`)

Polled from the frame timer on the UI task, 10 times a second. Every hook must
return at once: copy under a short lock, never wait for the network. All are
optional; `ctx` is passed back.

| Hook | Called | Contract |
| --- | --- | --- |
| `take_status` | every tick | Return true and fill `ps_status_t` when feed state, locating flag or a step changed. Step texts are UTF-8 within the scene charset (letters, digits, `±.,-/`). |
| `take_location` | every tick | New fix → the controller re-centres, re-bakes the map, clears the table when the fix moved > 1 NM and calls `set_area`. |
| `take_reports` | every tick, with a location | -1 = nothing new; else copy up to `max` reports (0 = empty sky). `age_s` should include the time the batch waited. |
| `set_area` | after a fix or a range change | Area for the next poll (range is the radar range, the feed caps it). |
| `request_route` / `take_route` | selection without a route | One request per callsign; `route->valid = false` for an unknown callsign. |
| `relocate` | Settings › Location tapped | Start locating again; report it through `take_status`. |

### Sensor hooks (`ps_sensors_t`)

Same rules as the platform hooks (polled every tick, return at once, all
optional). Implemented on the device by `app_compass`, on the PC by
`host/platform_pc.c` (`PS_SIM_HEADING`).

| Hook | Contract |
| --- | --- |
| `take_heading` | New reading → `ps_heading_t`: magnetic heading of the direction faced, `valid` (not moving fast), `calibrated`, `disturbed`. |
| `haptic` | Queue `PS_HAPTIC_TICK` (map-up change) or `PS_HAPTIC_ALERT` (overhead alert); never blocks. |
| `take_presses` | AI button short presses since the last call; each toggles map up. |

Map up (setting, orient button, AI button): in compass mode the map turns with
a calibrated heading (re-baked past 1°), with a faint amber wedge toward the
top and "HDG nnn°T" (true: magnetic + WMM2025 declination at the observer; "°M" until a location is known) under the range pill; without calibration it stays north
up and the line asks to turn the board. The look-up dial and clock positions
then count from the heading. Overhead alert (Off / 2 / 5 / 10 NM, default 5):
once a second the nearest visible airborne aircraft inside the distance that
has not alerted yet vibrates once and shows a 5 s toast; tapping it selects
the aircraft. An aircraft alerts again after leaving 1.5× the distance.

- Single owner: all state is read and written on the GSP render task (event
  callbacks, timers, canvas draw callback). `create` registers the canvas draw
  callback only after the view is complete.
- `app_plane_spotter_set_location()`, `app_plane_spotter_range_nm()` and
  `app_plane_spotter_aircraft_count()` must be called on the UI task (or before
  dispatch starts). Device adapters on other tasks hand data over through
  the platform hooks above.
- `settings_changed` runs on the UI task after every user change (pill,
  slider, segment); keep it short. The controller clamps settings passed in
  `config.settings`, so a stale stored blob cannot break the UI.
- `destroy` detaches the event callback and pointer observer, stops the timer
  and both canvases and flushes GSP before freeing.
- Errors from GSP setters are kept in the controller and returned by
  `set_location`; `create` fails and frees everything on the first error.

## Scene

```powershell
python tools/gen_scene.py
& "$HOME\.cache\esp-mosaico\gspc\0.6.1\gspc.exe" diagnose ui/main.json   # expect []
```

Keep touch targets ≥ 44 px and text clear of the R60 corners. Generated names:
`gsp_radar_<bind>_set_text`, `gsp_radar_event_is_<callback>`, `GSP_RADAR_BIND_RADAR`.
GSP labels use DejaVu for text and JetBrains Mono Bold for callsign, codes and
values (same family as the canvas datablocks).

## PC simulator

```powershell
& "$HOME\.claude\skills\mosaico-app\scripts\sim.ps1" -Project plane_spotter -Interactive
```

Environment variables (see `host/platform_pc.c`): `PS_SIM_LAT`, `PS_SIM_LON`,
`PS_SIM_RANGE`, `PS_SIM_LOC` (none | wifi | ip | shared | cached),
`PS_SIM_SEED` (0 = standard scenario), `PS_SIM_MIN_ALT`, `PS_SIM_HIDE_GROUND`,
`PS_SIM_FEED`, `PS_SIM_MAP` (north | compass), `PS_SIM_HEADING` (degrees or
`spin`; unset = no compass), `PS_SIM_UNCAL` (1 = not calibrated) and
`PS_SIM_ALERT` (0 | 2 | 5 | 10).

`PS_SIM_FEED=live` replaces the simulator with real data: `host/pc_live.c`
runs a worker thread that walks the locating screen (positioning steps are
skipped, the observer stays at `PS_SIM_LAT`/`PS_SIM_LON`), then polls adsb.lol /
adsb.fi and adsbdb with the system `curl`, through the same `ps_platform_t`
hooks and `app_codec` decoders as the device. Requests go to those public
services only; the log prints source, HTTP status, size and aircraft count.

```powershell
$env:PS_SIM_FEED = 'live'; & "$HOME\.claude\skills\mosaico-app\scripts\sim.ps1" -Project plane_spotter -Interactive
```
