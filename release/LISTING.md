# IDEA Center listing: Plane Spotter 1.0.0

Copy each field into the "Software" publishing form on mosaico.ai.

## Title

Plane Spotter

## Summary (500 characters max)

A live radar of the aircraft flying around you. Plane Spotter finds your location by itself over Wi-Fi and shows real ADS-B traffic on a dark radar scope. Tap an aircraft for its callsign, airline, type and route with progress, and the look-up dial tells you where to look in the sky. Compass mode turns the map with the board (true headings), and the board vibrates when an aircraft passes overhead. Aviation units throughout: NM, FL, kt, fpm.

## Software Category

Choose the closest match in the drop-down, for example "Tools", "Lifestyle"
or "Education", depending on what the site offers.

## GitHub Link

https://github.com/KalinVarbanov/mosaico-plane-spotter

## Images (first image is the cover)

Upload in this order (all 1920×1080):

1. `images/cover.jpg` (cover)
2. `images/02_select.png`
3. `images/03_look_up.png`
4. `images/04_compass.png`
5. `images/05_list_settings.png`

Also available: `images/icon_64.png` (64×64 icon).

## Software Files

`plane-spotter-1.0.0.irisfw` (Vibe Mode 0.2 System Update bundle, 1,445,299 bytes,
SHA-256 `4e1420844f11e9e2831d2b2e1d6024e368084e52ba66d691fad051787f3694a4`)

## Content (Markdown)

```markdown
## Plane Spotter

A live radar of the aircraft flying around you. It finds your location by itself, shows real ADS-B traffic on a dark radar scope, and tells you who an aircraft is, where it flies from and to, and where to look for it in the sky.

> For hobby and spotting only. Not for navigation or any safety-related use. Needs Wi-Fi set up in Vibe Mode.

### Features

- **Radar scope:** centred on you, range rings in NM, range from 2 to 250 NM, nearby airports.
- **Live traffic:** aircraft rotated by track and coloured by altitude, ATC-style labels with flight level and ground speed, climb and descent arrows, trails, and a pulsing ring on emergency squawks.
- **Tap an aircraft:** callsign, airline, registration and type, route with progress, altitude, ground speed, vertical speed and distance. Step through the traffic with ‹ ›.
- **Know where to look:** swipe up for details and the look-up dial: clock position, elevation above the horizon and closest approach.
- **Nearby list:** every aircraft sorted by distance.
- **Automatic location:** no GPS needed. Wi-Fi positioning, IP fallback, and the last fix is remembered. You can also set home_lat / home_lon in Vibe Mode Shared information.
- **Compass mode:** the map turns with the board, using its own magnetometer and IMU. Self-calibrating, with true headings from the World Magnetic Model 2025.
- **Overhead alert:** at 2, 5 or 10 NM the board vibrates and shows a toast; tap it to select the aircraft.
- **Settings saved on the board:** range, show above (altitude), labels, aircraft on the ground, map up, overhead alert.
- **Aviation units throughout:** NM, ft / FL, kt, fpm, degrees true.

### How to use

1. Set up Wi-Fi in Vibe Mode, then start Plane Spotter. It locates you and the traffic appears within seconds.
2. Tap an aircraft to select it. Swipe the sheet up for details, down to close it.
3. Use − / + at the top to change the range, ☰ for the nearby list and ⚙ for settings.
4. Press the AI button (or the N button) to switch between north-up and compass mode. For compass mode, turn the board slowly through a few full circles once; the calibration is kept.

### Data sources

- Traffic: [adsb.lol](https://adsb.lol) (ODbL), fallback [adsb.fi](https://adsb.fi) open data.
- Routes: [adsbdb.com](https://www.adsbdb.com).
- Positioning: [BeaconDB](https://beacondb.net).
- Airports: [OurAirports](https://ourairports.com) (public domain).
- Magnetic model: [WMM2025](https://www.ncei.noaa.gov/products/world-magnetic-model), NOAA/NCEI and BGS (public domain).

Personal, non-commercial use. The data comes from community networks, as is, and can be missing, late or wrong.

### Privacy

To work, the board sends your position and the chosen range to adsb.lol / adsb.fi, the callsign of the aircraft you select to adsbdb.com, and the nearby Wi-Fi access points (MAC address, signal strength and channel, no network names) to BeaconDB to find where you are. Your Wi-Fi password and network name are never sent or shown. Your last position and the settings are kept only on the board. The app has no account, no analytics and no other servers.

### Compatibility

- ESP-Mosaico (ESP32-S31), Vibe Mode 0.2 or later.
- No modules needed.
- Install with System Update the first time (the app adds its own settings partition).
- Built with ESP-IDF commit 7b9cc1ac and ESP-GSP 1.5.1.

### Source code

Full source, simulator support and build instructions are on GitHub (link above). Licensed under Apache 2.0.
```
