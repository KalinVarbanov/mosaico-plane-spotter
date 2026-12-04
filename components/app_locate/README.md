# app_locate

Observer position without GPS. Device only. Depends on `app_net` (scan,
HTTPS), `app_codec` (BeaconDB request/response, degree parsing) and
`mosaico_shared_get()` (read only). The order of the steps belongs to the
caller (`app_feed`).

| Function | Notes |
| --- | --- |
| `app_locate_shared` | `home_lat` / `home_lon` from Vibe Mode › Settings › Shared information, decimal degrees (`42.6977`, `23,3219`). Both keys must parse, otherwise ignored with a warning. Wins over everything else. |
| `app_locate_cached` / `app_locate_save` | Last Wi-Fi or IP fix with the BSSID of the router it was made on, NVS namespace `ps_locate` in the app-owned `nvs` partition (0x200000). Blob with a format number; a mismatch is ignored. |
| `app_locate_online` | Scan (up to 20 APs, `_nomap` excluded) → POST to `https://api.beacondb.net/v1/geolocate` with `considerIp` → Wi-Fi fix, or BeaconDB's IP fallback (city level, `APP_LOCATE_IP`). Reports each step to the progress callback for the locating screen. Blocks for several seconds; feed task only. |

Privacy: the request carries nearby access point BSSIDs and signal levels, no
SSIDs and no device identifiers; BeaconDB needs no account or key. The fix
stays on the device (NVS) and is shown only on the device.

Policy (in `app_feed`): shared info → cache when the router BSSID is the same
→ BeaconDB; "Locate again" in Settings forces BeaconDB; a router change found
by the minute check locates again quietly.
