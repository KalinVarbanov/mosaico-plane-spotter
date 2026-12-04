# Changelog

## 1.0.0 (2026-12-04)

First release.

- Live radar of the aircraft around you, centred on your position, with range
  rings in NM and a range from 2 to 250 NM.
- Aircraft rotated by track and coloured by altitude, ATC-style labels with
  flight level and ground speed, climb/descent arrows, trails and pulsing rings
  for emergency squawks (7500/7600/7700).
- Tap an aircraft: callsign, airline, registration and type, route with
  progress, altitude, ground speed, vertical speed and distance. Swipe up for
  details with the look-up dial: clock position, elevation above the horizon
  and closest approach.
- Nearby list sorted by distance.
- Automatic location without GPS: Shared information override, Wi-Fi
  positioning (BeaconDB), IP fallback, last fix remembered on the board.
- Compass mode (BMM150 + BMI270, self-calibrating) with true headings from the
  World Magnetic Model 2025; north-up mode; the AI button switches between them.
- Overhead alert at 2, 5 or 10 NM with vibration and a toast that selects the
  aircraft.
- Settings saved on the board: range, minimum altitude, labels, aircraft on
  the ground, map up, overhead alert.
- Live data from adsb.lol (fallback adsb.fi), routes from adsbdb.com.
- Aviation units throughout: NM, ft / FL, kt, fpm, degrees true.
