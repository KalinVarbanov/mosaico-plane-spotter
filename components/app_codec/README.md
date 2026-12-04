# app_codec

Portable decoders and encoders for the web services Plane Spotter uses.
C99 + libc, no allocation, no IDF. Depends on `app_traffic` (report and route
types). Used by `app_feed` / `app_locate` on the device and by the PC
simulator's live mode (`host/pc_live.c`).

| Function | Service | Notes |
| --- | --- | --- |
| `codec_adsb_decode` | adsb.lol `v2/lat/…/lon/…/dist/…`, adsb.fi `api/v3/lat/…/lon/…/dist/…` (readsb JSON) | Skips aircraft without a position and emitter category C* (towers, ground vehicles, obstacles). Non-ICAO addresses (`~abc123`) keep `CODEC_NON_ICAO_FLAG`. `alt_baro: "ground"` → `on_ground`. `baro_rate` preferred over `geom_rate`. A truncated document keeps the aircraft that were complete. |
| `codec_adsbdb_route` | adsbdb `v0/callsign/{cs}` | IATA code when it fits, else ICAO; city = municipality, cut on a UTF-8 boundary. `CODEC_ROUTE_UNKNOWN` for `"unknown callsign"`. Callers must still check `traffic_route_plausible` (route databases have stale entries). |
| `codec_geolocate_request` / `_decode` | BeaconDB `v1/geolocate` (Ichnaea API) | The request always sets `considerIp`, so the IP fallback comes in the same call; `"fallback": "ipf"` marks it. |
| `codec_source_*` | traffic source choice | adsb.lol first, adsb.fi as fallback. 429 / 5xx back off for `Retry-After` (default 15 s, max 300 s), other 4xx for 10 minutes, no reply for 5 s. Poll every `CODEC_POLL_MS` (5 s): adsb.lol answers 429 to a 2 s cadence. |
| `codec_parse_degrees` | shared information `home_lat` / `home_lon` | Accepts a decimal comma and spaces; rejects anything else. |

The JSON scanner (`codec_json.c`, private) walks the text once without a
tree: a 250 KB aircraft list needs no extra memory. Strings are decoded with
basic escapes; non-ASCII `\u` escapes become `?` (callsigns and codes are ASCII;
city names arrive as raw UTF-8 and pass through).

airplanes.live is not a source: it answers anonymous clients with 403 and asks
projects to register by e-mail.

## Host test (from the project folder)

```powershell
gcc -O2 -Wall -Wextra -Icomponents/app_geo/include -Icomponents/app_traffic/include -Icomponents/app_codec/include components/app_geo/app_geo.c components/app_traffic/app_traffic.c components/app_codec/app_codec.c components/app_codec/codec_json.c components/app_codec/codec_source.c components/app_codec/test/test_app_codec.c -lm -o build-test/test_app_codec.exe; ./build-test/test_app_codec.exe
```
