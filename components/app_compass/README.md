# app_compass

Device adapter for the board sensors: BMM150 + BMI270 compass, vibration motor
and the AI button. Implements the controller's `ps_sensors_t` hooks
(`app_plane_spotter.h`). The math is in the portable `app_heading`.

## Usage

```c
const ps_sensors_t *sensors = NULL;
if (app_compass_start(&sensors) != ESP_OK) { /* run without them */ }
config.sensors = sensors;   /* NULL is fine */
```

Call once, after `nvs_flash_init()`. Hooks stay valid until reboot. A part that
fails to start leaves its hook NULL (compass → `take_heading`, motor →
`haptic`, AI button → `take_presses`); the call fails only when nothing works.

## Tasks and threading

| Task | Stack | Prio | Work |
| --- | --- | --- | --- |
| `compass` | 4096 | 4 | `vTaskDelayUntil` paces it at the BMM150 rate (10 Hz preset; `bsp_magnetometer_read()` does not wait for new data); reads the accelerometer, updates the fit, heading and filter (τ 1 s), publishes under a spinlock, saves the calibration. |
| `motor` | 2560 | 4 | Plays queued patterns: tick 22 ms; alert 2 × 120 ms. |

Hooks run on the UI task and only copy under the spinlock or queue without
waiting. The AI button counts single clicks (the controller toggles map up).

## Calibration

Hard-iron centre and radius live in the app-owned `nvs` partition (0x200000),
namespace `ps_compass`, key `cal` (format 5; older formats are ignored).
Saved once the fit is ready and again when the centre moved 5 % of the radius (at most once a minute). With a
saved calibration the compass is usable at boot. `disturbed` is set when the
field strength is outside 0.75..1.25 of the calibrated radius (a magnet, a
module or metal nearby).

## Mounting

BMI270: panel = sensor axes (verified in `projects/attitude`). BMM150[0]
(0x11) is mounted upside down: panel x = −sensor y, panel y = −sensor x,
panel z = −sensor z (`MAG_MOUNT`). Found on the board with the top edge
toward north, east, south and west; checked result: 4 / 108 / 191 / 256°
(about ±15°, partly local interference at the test spot).

Raw BMM150 values are fixed point, whole µT; noise about ±3 µT. Sensor 0 sees
a large constant offset (about 600 µT, magnets on the board) that the
hard-iron fit removes. BMM150[1] (0x12) reads −32768 on y (saturated) on this
board and is not used. Holding the AI button shifts sensor 0 by 25..50 µT
(a click is absorbed by the 1 s filter).

One state line a minute:

```
app_compass: mag x y z acc ax ay az | c cx cy cz r R | cal x y z | hdg H ratio Q ready 0/1 n SAMPLES
```

How the mounting was found (repeat it for a new board revision): keep the last
minutes of raw samples in RAM, take marks from the samples a few seconds
before a button press, dump both repeatedly to the log (the stream drops
chunks while the board moves), and replay the samples through `app_heading`
on the PC.

## Dependencies

`app_heading`, `app_plane_spotter` (hook types), `esp-mosaico-bsp` (IMU,
magnetometer, motor, buttons), `nvs_flash`, `esp_timer`, `log`.
