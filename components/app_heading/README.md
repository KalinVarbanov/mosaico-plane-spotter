# app_heading

Portable compass math (C99 + libm, no allocation, no IDF): sensor mounting,
magnetometer hard-iron self-calibration, tilt-compensated heading and
smoothing. Used by `app_compass` on the device; tested on the PC.

## Responsibilities

- `heading_mount_apply()`: sensor axes → panel axes (x right, y toward the top
  edge, z out of the screen).
- `heading_fit_*`: running sphere fit `|m − c| = r` over samples taken while
  the board turns. A sample is used only after it moved 25 % of the expected
  field from the last one (sensor noise must not count as turning), old samples fade (≈33 samples of memory), and a weak
  pull toward the previous centre keeps unobserved axes in place (a flat turn
  cannot see the z offset). `heading_fit_ready()` needs ≥10 samples whose last
  32 cover 4 of the 6 directions ±x ±y ±z around their mean (a flat turn of
  more than half a circle) and spread 0.3..1.6 × the expected field (RMS
  around the mean): noise at rest (a few µT) never passes. A fit started from a saved calibration keeps it
  until new samples are ready, so holding the board still never moves it.
- `heading_compute()`: magnetic heading of the direction the user faces, the
  horizontal direction square to the panel x axis: the top edge when flat, the
  back of the board when upright, unchanged by roll. Rejects |accel| outside
  0.6..1.4 g (moving) and an x axis pointing up or down.
- `heading_filter_update()`: wrap-safe low-pass (unit vector, time constant).

Headings are **magnetic**. The controller adds the declination from `app_wmm`.

## Units and threading

Accelerometer in g, pointing up at rest. Magnetometer in any unit, the same
for one fit (`field` in `heading_fit_init()` is the Earth field in that unit).
No shared state: one fit/filter per caller task.

## Test

```
gcc -O2 -Wall -Wextra -Icomponents/app_heading/include components/app_heading/app_heading.c components/app_heading/test/test_app_heading.c -lm -o build-test/test_app_heading.exe; ./build-test/test_app_heading.exe
```

Covers flat / tilted / upright / rolled poses, degenerate inputs, the fit
after a flat turn and after tilted turns (offset −31, 55, 120), a noisy flat
turn, noise at rest that must not calibrate, a saved calibration kept during a wiggle, and the filter across north.
