# main: device composition root

Initializes NVS, starts Recovery, loads the UI bundle, prepares the display,
starts GSP, starts the data task (`app_feed`) and creates the
`app_plane_spotter` controller with its hooks, in that order. It contains no drawing, input or
network policy and exports no headers.

Private dependencies: `app_display`, `app_feed`, `app_plane_spotter`, Iris,
Recovery, bundle loading, screen mirroring, app description (version), NVS
and logging. Pins and
overrides live in `idf_component.yml`.

User settings (range, show above, labels, ground traffic) are loaded from NVS
namespace `plane_spotter`, key `settings` (a versioned blob; unknown versions
fall back to defaults) and saved from the controller's `settings_changed`
callback. The NVS partition is the app-owned one at `0x200000`.

`app_main()` runs once in task context and returns after startup; the
controller lives until reboot. Bundle, display or controller failures are
logged and leave Recovery reachable. If `app_feed` cannot start, the
controller runs with simulated traffic instead (SIM). The User-Agent sent to
every service is `PlaneSpotter/<version> (ESP-Mosaico)`.
