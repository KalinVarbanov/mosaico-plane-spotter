# app_net

Wi-Fi station on the network saved in Vibe Mode, a Wi-Fi scan for
positioning and a small HTTPS client. Device only (ESP-IDF). Depends on
`app_config` for the credentials.

## Contract

| Function | Context | Notes |
| --- | --- | --- |
| `app_net_start(user_agent)` | task, once | Reads the credentials with `app_config_load_wifi()`, copies them into the driver config and clears every buffer. `WIFI_STORAGE_RAM`: nothing is written to the Wi-Fi NVS. Reconnects forever with back-off 1 → 30 s. Returns `ESP_ERR_NVS_NOT_FOUND` (state `APP_NET_NO_CONFIG`) when no Wi-Fi is set up. |
| `app_net_state`, `app_net_bssid` | any | `app_net_bssid` reads the joined AP (for "re-locate when the router changes"). |
| `app_net_wait_connected(ms)` | task | False on timeout or without configuration. |
| `app_net_scan` | task | Blocking active scan (~2 s) while connected. Networks whose SSID ends in `_nomap` opt out of positioning and are skipped. Only BSSID, RSSI and channel leave the module. |
| `app_net_http` | task | GET or JSON POST, CA bundle verification, `User-Agent` from `app_net_start`. One request at a time (mutex). Body up to `cap-1` bytes plus NUL; `truncated` when larger. `Retry-After` (seconds) is reported for back-off. Returns `ESP_OK` whenever an HTTP reply arrived, whatever its status. |

Credentials are never logged, shown or written back; the SSID is not shown
either (the locating screen says "connected").

Memory: Wi-Fi/LWIP buffers and mbedTLS allocate from PSRAM
(`CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`, `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC`).
The scan record buffer is module-owned, not on the caller's stack. The caller
of `app_net_http` needs about 8 KB of stack for the TLS handshake.

## Usage

```c
ESP_ERROR_CHECK_WITHOUT_ABORT(app_net_start("PlaneSpotter/1.0 (ESP-Mosaico)"));
if (app_net_wait_connected(20000)) {
    app_net_reply_t reply;
    if (app_net_http(url, NULL, buf, cap, 10000, &reply) == ESP_OK && reply.status == 200) {
        /* buf holds reply.len bytes + NUL */
    }
}
```
