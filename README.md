# Plane Spotter for ESP-Mosaico

A live radar of the aircraft flying around you, for the
[ESP-Mosaico](https://mosaico.ai) board. Tap an aircraft to see its callsign,
type, route and flight data, and where to look for it in the sky.

> Status: in development. Radar, selection sheet, details with the look-up
> dial, nearby list, settings (saved in NVS), the locating screen and live
> traffic from adsb.lol / adsb.fi with adsbdb routes run in the PC simulator
> (`PS_SIM_FEED=live`). The device firmware has Wi-Fi, automatic location
> (shared info → cache → BeaconDB Wi-Fi / IP) and the live feed, tested on the
> board. Compass mode (BMM150 + BMI270, self-calibrating), the overhead alert
> with vibration and the AI button run on the board; the magnetometer
> mounting is verified on the board (headings within about ±15°). Compass headings are true
> (`°T`): WMM2025 gives the declination at the observer (`°M` until a location
> is known).

## Planned features

- Radar scope centred on you with range rings in NM and a range from 2 to 250 NM.
- Aircraft rotated by track and coloured by altitude, with ATC-style labels.
- Selected aircraft: route with progress, altitude, ground speed, vertical
  speed, distance; trail and 2-minute vector.
- "Look up": clock position and elevation above the horizon, closest approach.
- Automatic location without GPS (Wi-Fi positioning, IP fallback).
- North-up or compass mode, overhead alert with vibration, emergency squawks.

Aviation units throughout: NM, ft / FL, kt, fpm.

## Data sources

Traffic: [adsb.lol](https://adsb.lol) (fallback [adsb.fi](https://adsb.fi) open data).
Routes and aircraft: [adsbdb.com](https://www.adsbdb.com). Positioning:
[BeaconDB](https://beacondb.net). Map data: Natural Earth, OurAirports.
Personal, non-commercial use. Needs Wi-Fi configured in Vibe Mode.

## Build and run

From the workspace root (`C:\WORKS\Mosaico\esp-mosaico-vibe`):

```powershell
python mosaico.py project sim --project projects/plane_spotter --interactive
python mosaico.py iris system-update --project projects/plane_spotter
```

Use `system-update` for the first install and when partitions or resources
change; `app-update` for code-only changes.

Host test of the geometry (from this folder, MSYS2 gcc on PATH):

```powershell
gcc -O2 -Wall -Wextra -Icomponents/app_geo/include components/app_geo/app_geo.c components/app_geo/test/test_app_geo.c -lm -o build-test/test_app_geo.exe; ./build-test/test_app_geo.exe
```

Simulator states: `PS_SIM_LAT`, `PS_SIM_LON`, `PS_SIM_RANGE`, `PS_SIM_LOC`
(`none|wifi|ip|shared|cached`), `PS_SIM_SEED` (traffic scenario, 0 = default), `PS_SIM_MIN_ALT` (ft),
`PS_SIM_HIDE_GROUND` (1 = hide).

## Layout

| Path | Role |
| --- | --- |
| `main/` | Device composition root |
| `components/app_plane_spotter/` | Portable GSP controller, radar renderer, scene generator, PC adapter |
| `components/app_geo/` | Portable flight geometry with host test |
| `components/app_display/` | Display and touch for GSP |
| `components/app_config/` | Read-only Vibe Mode shared information |

See [AGENTS.md](AGENTS.md) for component boundaries and planned adapters.

## License

Apache-2.0. DejaVu fonts: see `components/app_plane_spotter/ui/fonts/LICENSE`.
