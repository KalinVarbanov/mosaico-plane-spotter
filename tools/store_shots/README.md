# Store images

Composes the IDEA Center images in `release/images/` (1920×1080) and the 64×64
icon from real simulator captures. Nothing is drawn by hand: every screen is a
480×480 canvas capture of the PC simulator with live traffic.

| Output | Layout | Captures |
| --- | --- | --- |
| `cover.jpg` | Headline, unit chips, hero device | `radar` |
| `02_select.png` | Feature: device right, three points | `selected` |
| `03_look_up.png` | Feature: device left, three points | `details` |
| `04_compass.png` | Pair | `compass`, `compass_toast` |
| `05_list_settings.png` | Trio | `list`, `radar`, `settings` |
| `icon_64.png` | Drawn: amber aircraft on scope rings | — |

## Steps (Windows, PowerShell)

1. Start the capture receiver (saves POSTed canvas PNGs):

   ```powershell
   python tools/store_shots/receiver.py <capture-dir>
   ```

2. Start the simulator with live traffic, from `C:\WORKS\Mosaico\esp-mosaico-vibe`:

   ```powershell
   $env:PS_SIM_FEED='live'; $env:PS_SIM_RANGE='50'; $env:PS_SIM_VERSION='1.0.0'; $env:PS_SIM_ALERT='10'
   python mosaico.py project sim --project projects/plane_spotter --interactive
   ```

   Pick a busy time of day (10+ aircraft within 50 NM).

3. In the simulator page (http://127.0.0.1:3222/) bring up each state and
   capture it from the browser console:

   ```js
   fetch('http://127.0.0.1:3299/', {method: 'POST', body: JSON.stringify(
       {name: 'radar', data: document.querySelector('canvas').toDataURL('image/png')})})
   ```

   - `radar`: start screen. `selected`: tap an aircraft with a route.
     `details`: swipe the sheet up. `list` and `settings`: the bottom buttons.
   - `compass` and `compass_toast`: restart with `PS_SIM_MAP='compass'`,
     `PS_SIM_HEADING='64'`, `PS_SIM_ALERT='5'`. For the toast, open Settings,
     tap **10 NM** (changing the distance re-arms aircraft already inside it),
     go back and capture within the 5 s the toast stays up; run the clicks and
     the `fetch` in one go.

4. Compose (Segoe UI from `C:\Windows\Fonts`):

   ```powershell
   python tools/store_shots/make_assets.py <capture-dir> release/images C:/Windows/Fonts/segoeui.ttf C:/Windows/Fonts/segoeuib.ttf C:/Windows/Fonts/segoeuil.ttf
   ```

5. Look at every image at full size before publishing.
