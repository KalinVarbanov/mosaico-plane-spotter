# Plane Spotter for ESP-Mosaico

A live radar of the aircraft flying around you, for the
[ESP-Mosaico](https://mosaico.ai) board. It finds your location by itself,
shows real ADS-B traffic on a dark radar scope, and tells you who an aircraft
is, where it flies from and to, and where to look for it in the sky. Aviation
units throughout: NM, ft / FL, kt, fpm and degrees true.

![Plane Spotter](release/images/cover.jpg)

> For hobby and spotting only. Not for navigation, air traffic control or any
> safety-related use. Data comes from community ADS-B networks and can be
> missing, late or wrong.

![Tap an aircraft](release/images/02_select.png)
![Know where to look](release/images/03_look_up.png)
![Compass mode](release/images/04_compass.png)

## Features

| Feature | What it does |
| --- | --- |
| Radar scope | Centred on you, range rings in NM, range 2 to 250 NM, nearby airports |
| Traffic | Aircraft rotated by track, coloured by altitude, ATC-style labels (FL and ground speed, climb/descent arrows), trails, pulsing ring on emergency squawks |
| Selection sheet | Callsign, airline, registration, type, route with progress, ALT, GS, V/S, DIST; ‹ › steps through the traffic |
| Details | Track, bearing, squawk, registration, NM flown and time left, and the look-up dial: clock position, elevation above the horizon, closest approach |
| Nearby list | Every aircraft sorted by distance; tap one to select it |
| Location | Automatic without GPS: Shared information `home_lat`/`home_lon` → Wi-Fi positioning (BeaconDB) → IP → last fix kept on the board |
| Compass mode | The map turns with the board (BMM150 + BMI270, self-calibrating); headings are true (WMM2025 declination) |
| Overhead alert | 2, 5 or 10 NM: vibration and a toast; tap the toast to select the aircraft |
| Settings | Range, show above (altitude), labels, aircraft on the ground, map up, overhead alert; saved on the board |

## Hardware

- ESP-Mosaico (ESP32-S31, 480×480 touch display), Vibe Mode 0.2 or later.
- Wi-Fi set up in Vibe Mode (the app reads it, never changes it).
- No modules needed: the compass uses the board's own BMM150 and BMI270.

## How to use

| Input | Action |
| --- | --- |
| Tap an aircraft | Select it and open the sheet |
| Swipe the sheet up / down | Open details / close them |
| ‹ › in the sheet | Previous / next aircraft by distance |
| − / + at the top | Change the range |
| ☰ (bottom left) | Nearby list |
| N / compass button | North-up or compass mode |
| ⚙ (bottom right) | Settings; tap Location to locate again |
| AI button | Switch between north-up and compass mode |
| Tap the overhead toast | Select that aircraft |

For compass mode, turn the board slowly through a few full circles once: the
calibration is kept on the board.

## Install a release

Download `release/plane-spotter-1.0.0.irisfw` and install it from the project
folder (`esp-mosaico-vibe\projects\plane_spotter`) with the board connected:

```powershell
python ..\..\mosaico.py iris system-update --bundle release/plane-spotter-1.0.0.irisfw
```

Use System Update for the first install: the app adds its own NVS partition.

## Build from source

From the workspace root (`C:\WORKS\Mosaico\esp-mosaico-vibe`):

```powershell
python mosaico.py project sim --project projects/plane_spotter --interactive
python mosaico.py iris system-update --project projects/plane_spotter
```

Simulator variables (`components/app_plane_spotter/host/platform_pc.c`):
`PS_SIM_FEED=live` (real traffic), `PS_SIM_LAT`, `PS_SIM_LON`, `PS_SIM_RANGE`,
`PS_SIM_LOC` (`none|wifi|ip|shared|cached`), `PS_SIM_SEED`, `PS_SIM_MIN_ALT`,
`PS_SIM_HIDE_GROUND`, `PS_SIM_MAP=compass`, `PS_SIM_HEADING`, `PS_SIM_ALERT`,
`PS_SIM_VERSION`.

Host tests (MSYS2 gcc on PATH, from this folder; the exact command is at the
top of each test file), for example:

```powershell
gcc -O2 -Wall -Wextra -Icomponents/app_geo/include components/app_geo/app_geo.c components/app_geo/test/test_app_geo.c -lm -o build-test/test_app_geo.exe; ./build-test/test_app_geo.exe
```

Tests: `app_geo`, `app_traffic`, `app_codec`, `app_heading`, `app_wmm` (against
NOAA's official WMM2025 test values).

## Data sources

Traffic: [adsb.lol](https://adsb.lol) (fallback [adsb.fi](https://adsb.fi)
open data). Routes and aircraft: [adsbdb.com](https://www.adsbdb.com).
Positioning: [BeaconDB](https://beacondb.net). Airports:
[OurAirports](https://ourairports.com) (public domain). Magnetic model:
[WMM2025](https://www.ncei.noaa.gov/products/world-magnetic-model), NOAA/NCEI
and BGS (public domain). Personal, non-commercial use: adsb.fi open data is
for personal, non-commercial use only, and adsb.lol data is under the ODbL.
All data is provided as is and can be missing, late or wrong.

## Privacy

To work, the board sends:

- your position and the chosen range to adsb.lol / adsb.fi,
- the callsign of the aircraft you select to adsbdb.com,
- the nearby Wi-Fi access points (MAC address, signal strength and channel, no
  network names) to BeaconDB to find where you are.

The Wi-Fi password and network name are read from Vibe Mode only to connect;
they are never sent, logged or shown. The last position, the compass
calibration and the settings are kept only on the board. There is no account,
no analytics and no other server.

## Layout

| Path | Role |
| --- | --- |
| `main/` | Device composition root |
| `components/app_plane_spotter/` | Portable GSP controller, radar renderer, scene generator, PC adapter |
| `components/app_geo/` | Flight geometry (projection, elevation, closest approach) |
| `components/app_traffic/` | Aircraft table and traffic simulator |
| `components/app_codec/` | adsb.lol / adsb.fi, adsbdb and BeaconDB codecs |
| `components/app_heading/`, `components/app_wmm/` | Compass math and the World Magnetic Model |
| `components/app_net/`, `app_locate/`, `app_feed/`, `app_compass/` | Device adapters: Wi-Fi, location, data task, compass |
| `components/app_display/`, `app_config/` | Display and touch; read-only Vibe Mode shared information |
| `tools/store_shots/` | Store image generator |
| `release/` | Release bundle, store images, IDEA Center listing |

See [AGENTS.md](AGENTS.md) for component boundaries.

## License

Apache-2.0, see [LICENSE](LICENSE). DejaVu fonts: see
`components/app_plane_spotter/ui/fonts/LICENSE`; JetBrains Mono: SIL OFL 1.1
(`JetBrainsMono-OFL.txt` in the same folder). WMM2025 coefficients: public
domain (NOAA/NCEI).
