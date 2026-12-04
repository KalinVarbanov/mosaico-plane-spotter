# app_feed

The device's data task. It joins Wi-Fi (`app_net`), locates the observer
(`app_locate`), polls the traffic sources and adsbdb routes (`app_codec`), and
implements the controller's `ps_platform_t` hooks. Device only. Depends on
`app_plane_spotter` (hook and status types), `app_traffic`, `app_codec`,
`app_locate`, `app_net`.

## Threading

- One FreeRTOS task `ps_feed` (10 KB stack, priority 3, below the GSP render
  task) does all network I/O.
- The hooks run on the GSP render task (the controller's 10 Hz frame timer).
  They only copy under a mutex that the data task holds for copies, never
  across I/O, so the UI never waits for the network.
- Buffers in PSRAM: 512 KB response body, two report arrays of
  `TRAFFIC_MAX` (decode target and hand-over batch).

## Behaviour

| Phase | What happens | Shown |
| --- | --- | --- |
| Boot | Locating screen: Wi-Fi (20 s wait) → location (`app_locate` policy) → first traffic batch. The screen closes once a batch arrived or failed with a known location. | Steps with ✓ / ✕ / — and a short result |
| No Wi-Fi set up | Shared info or the cached fix still give a position; no traffic. | `NO WI-FI` |
| Running | Traffic every 5 s from adsb.lol, adsb.fi while adsb.lol backs off (`Retry-After`). Route lookup when the controller asks (selected aircraft). Router change checked every minute. | `LIVE`, or `OFFLINE` after 15 s without a batch |
| No location | Stays on the locating screen; retries every minute. | Failed steps |
| Locate again | Settings › Location: the full sequence, BeaconDB forced. | Locating screen |

Report ages: `age_s` from the feed (`seen_pos`) plus the time the batch waited
for the UI, so the table dead-reckons positions to "now".

## Usage (main)

```c
const ps_platform_t *platform = NULL;
const app_feed_config_t feed = {.user_agent = "PlaneSpotter/1.0 (ESP-Mosaico)"};
if (app_feed_start(&feed, &platform) != ESP_OK) {
    /* platform stays NULL: run with demo_traffic */
}
app_plane_spotter_config_t ui = {.platform = platform, .demo_traffic = platform == NULL};
```
