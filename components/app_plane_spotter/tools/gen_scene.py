# SPDX-License-Identifier: Apache-2.0
"""Generate ui/main.json and the radar canvas placeholder for Plane Spotter.

Radar scene: full-screen radar canvas, range pill (- / value / +), aircraft
count, feed status, location line, bottom bar, selection sheet, details page,
nearby list, settings and the locating screen. The confirmed design is
C:/WORKS/Mosaico/design/plane-spotter-prototype.html.
Run after editing, then commit both files:  python tools/gen_scene.py
"""
import json
import struct
import zlib
from pathlib import Path

UI = Path(__file__).resolve().parent.parent / "ui"
REGULAR = "fonts/DejaVuSans.ttf"
BOLD = "fonts/DejaVuSans-Bold.ttf"
MONO_BOLD = "fonts/JetBrainsMono-Bold.ttf"
INK = "#E8EDF2"
MUTE = "#7C8794"
DIM = "#4A5560"
AMBER = "#FFB020"
RED = "#FF4040"
GLASS = "#080C10C8"
BG = "#04070A"
DIGITS = "0123456789"

objects = []


def add(obj):
    objects.append(obj)
    return obj


def label(text, x, y, w, h, name=None, size=14, color=INK, align="left", bold=False, charset=None, **kw):
    o = {"type": "label", "x": x, "y": y, "w": w, "h": h, "text": text, "font_size": size,
         "fg_color": color, "text_align": align}
    if name:
        o["name"] = name
        o["bind"] = name
    if bold:
        o["font"] = BOLD
    if charset:
        o["font_charset"] = charset
    o.update(kw)
    return add(o)


def png(path, w, h, rgb):
    raw = b"".join(b"\x00" + bytes(rgb) * w for _ in range(h))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


# --- radar canvas (drawn by ps_radar.c through esp_gsp_canvas_set_draw_cb) ---
add({"type": "image", "name": "radar", "bind": "radar", "x": 0, "y": 0, "w": 480, "h": 480,
     "image": "radar_placeholder.png", "codec": "lossless"})

# --- range pill: 44 px touch targets, clear of the R60 corners ---------------
add({"type": "container", "x": 152, "y": 18, "w": 176, "h": 44, "radius": 22, "bg_color": GLASS})
for name, x, glyph in (("range_minus", 154, "\u2212"), ("range_plus", 282, "+")):
    add({"type": "button", "name": name, "callback": name, "x": x, "y": 20, "w": 44, "h": 40,
         "radius": 20, "bg_color": "#00000000"})
    label(glyph, x, 20, 44, 40, size=26, align="center")
label("25 NM", 198, 18, 84, 44, name="range_value", size=17, bold=True, align="center",
      charset=DIGITS + " NM.")

# --- status line --------------------------------------------------------------
label("0", 44, 24, 44, 30, name="count", size=15, bold=True, charset=DIGITS)
label("\u2708", 88, 24, 24, 30, size=15, color=MUTE)  # clear of a 3-digit count
label("SIM", 340, 24, 96, 30, name="feed", size=11, bold=True, color=AMBER, align="right",
      charset="ABCDEFGHIJKLMNOPQRSTUVWXYZ -\u2026")
label("LOCATING\u2026", 44, 428, 130, 24, name="location", size=11, color=MUTE,
      charset="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 \u00b1\u2026.,-m")
# Compass mode: heading under the range pill (empty when the map is north up).
label("", 100, 64, 280, 18, name="hdg", size=12, font=MONO_BOLD, color=AMBER, align="center",
      charset="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 \u00b0\u00b7-")

# --- selection sheet (bottom 200 px; shown by the controller on a tap) --------
# Children use coordinates relative to their parent. The bottom row stays
# inside the R60 corner arcs (inset at the stats baseline is < 15 px).
UPPER = "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
CODE_CHARS = UPPER + DIGITS + "—"
TEXT_CHARS = UPPER + UPPER.lower() + DIGITS + " .,-/()'·—&~"
# Airport and airline names from adsbdb are UTF-8: Latin-1 and Latin
# Extended-A letters cover European and Turkish names ("Arnavutköy", "Łódź").
TEXT_CHARS += "".join(chr(c) for c in range(0xC0, 0x180) if chr(c).isalpha() and c not in (0x132, 0x133))  # no IJ ligatures in the mono font
VALUE_CHARS = DIGITS + " FLGNDktNMfpm.,+−—"
SHEET = {"parent_name": "sheet"}


def group(name, x, y, w, h, hidden=False, parent="sheet", **kw):
    o = {"type": "container", "name": name, "bind": name, "bind_target": "visible", "x": x, "y": y,
         "w": w, "h": h}
    if hidden:
        o["hidden"] = True
    if parent:
        o["parent_name"] = parent
    o.update(kw)
    return add(o)


# --- bottom bar: list, orientation and settings (hidden while the sheet is open)
# The orient button shows "N"; in compass mode it gets an amber ring.
group("bar", 148, 408, 184, 52, parent=None)
for i, (name, glyph) in enumerate((("open_list", "\u2630"), ("orient", "N"), ("open_settings", "\u2699"))):
    add({"type": "button", "name": name, "callback": name, "x": 66 * i, "y": 0, "w": 52, "h": 52, "radius": 26,
         "bg_color": "#080C10CC", "border_color": "#1C2630", "border_width": 1, "parent_name": "bar"})
    if name == "orient":
        group("orient_on", 66 * i, 0, 52, 52, hidden=True, parent="bar", radius=26, bg_color="#00000000",
              border_color=AMBER, border_width=2)
        label(glyph, 66 * i, 0, 52, 50, size=20, font=MONO_BOLD, align="center", parent_name="bar")
    else:
        label(glyph, 66 * i, 0, 52, 50, size=22, align="center", parent_name="bar")

group("sheet", 0, 280, 480, 200, hidden=True, parent=None, radius=26, bg_color="#090D11F5",
      border_color="#1D2833", border_width=1)
add({"type": "shape", "shape": "rect", "x": 218, "y": 8, "w": 44, "h": 5, "radius": 3, "bg_color": "#2F3B47",
     **SHEET})
label("—", 30, 18, 150, 38, name="sheet_callsign", size=26, font=MONO_BOLD,
      charset=UPPER + DIGITS + "-", **SHEET)
label("—", 184, 28, 52, 20, name="sheet_type", size=11, font=MONO_BOLD, align="center", color=BG,
      bg_color=INK, radius=6, charset=CODE_CHARS, **SHEET)
group("sheet_squawk_box", 242, 28, 46, 20, hidden=True, radius=6, bg_color=RED)
label("7700", 0, 0, 46, 20, name="sheet_squawk", size=11, font=MONO_BOLD, align="center", charset=DIGITS,
      parent_name="sheet_squawk_box")
for name, x, glyph in (("sheet_prev", 356, "‹"), ("sheet_next", 404, "›")):
    add({"type": "button", "name": name, "callback": name, "x": x, "y": 18, "w": 44, "h": 40, "radius": 12,
         "bg_color": "#0D141A", "border_color": "#1D2833", "border_width": 1, **SHEET})
    label(glyph, x, 18, 44, 38, size=24, align="center", **SHEET)
label("—", 30, 60, 420, 20, name="sheet_sub", size=13, color=MUTE, overflow="ellipsis",
      charset=TEXT_CHARS, **SHEET)

# Route row (hidden when no route is known) and its replacement.
group("sheet_route", 0, 86, 480, 44)
ROUTE = {"parent_name": "sheet_route"}
label("—", 30, 0, 90, 24, name="route_from", size=20, font=MONO_BOLD, charset=CODE_CHARS, **ROUTE)
label("—", 30, 24, 120, 16, name="route_from_name", size=11, color=MUTE, overflow="ellipsis",
      charset=TEXT_CHARS, **ROUTE)
label("—", 360, 0, 90, 24, name="route_to", size=20, font=MONO_BOLD, align="right", charset=CODE_CHARS,
      **ROUTE)
label("—", 330, 24, 120, 16, name="route_to_name", size=11, color=MUTE, align="right",
      overflow="ellipsis", charset=TEXT_CHARS, **ROUTE)
add({"type": "progress", "name": "route_progress", "x": 128, "y": 9, "w": 224, "h": 4, "radius": 2,
     "value": 0, "bg_color": "#34424F", "fg_color": AMBER, **ROUTE})
group("sheet_noroute", 30, 88, 420, 40, hidden=True, radius=12, border_color="#22303C", border_width=1)
label("ROUTE UNKNOWN", 0, 0, 420, 40, size=11, bold=True, color=MUTE,
      align="center", parent_name="sheet_noroute")

# Stats: caption + value in four columns.
for i, (cap, name) in enumerate((("ALT", "stat_alt"), ("GS", "stat_gs"), ("V/S", "stat_vs"),
                                 ("DIST", "stat_dist"))):
    x = 30 + 106 * i
    label(cap, x, 140, 100, 14, size=10, bold=True, color=MUTE, **SHEET)
    label("—", x, 154, 104, 24, name=name, size=17, font=MONO_BOLD, charset=VALUE_CHARS, **SHEET)
label("SWIPE UP · DETAILS", 140, 182, 200, 14, size=10, bold=True, color=DIM, align="center", **SHEET)

# --- details page (full screen over the radar; swipe up or tap on the sheet) --
# Fits 480 px without scrolling. Look-up box: dial canvas drawn by ps_radar.c.
DET = {"parent_name": "details"}
group("details", 0, 0, 480, 480, hidden=True, parent=None, bg_color=BG)
add({"type": "button", "name": "details_back", "callback": "details_back", "x": 62, "y": 18, "w": 44, "h": 44,
     "radius": 22, "bg_color": "#0B1116", "border_color": "#1C2630", "border_width": 1, **DET})
label("‹", 62, 18, 44, 42, size=26, align="center", **DET)
label("—", 120, 18, 240, 44, name="det_callsign", size=22, font=MONO_BOLD, align="center",
      charset=UPPER + DIGITS + "-", **DET)
label("—", 360, 30, 52, 20, name="det_type", size=11, font=MONO_BOLD, align="center", color=BG,
      bg_color=INK, radius=6, charset=CODE_CHARS, **DET)
label("—", 60, 64, 360, 20, name="det_air", size=13, color=MUTE, align="center", overflow="ellipsis",
      charset=TEXT_CHARS, **DET)
group("det_route", 0, 90, 480, 76, parent="details")
DROUTE = {"parent_name": "det_route"}
label("—", 38, 0, 110, 36, name="det_from", size=30, font=MONO_BOLD, charset=CODE_CHARS, **DROUTE)
label("—", 38, 36, 140, 16, name="det_from_name", size=11, color=MUTE, overflow="ellipsis",
      charset=TEXT_CHARS, **DROUTE)
label("—", 332, 0, 110, 36, name="det_to", size=30, font=MONO_BOLD, align="right", charset=CODE_CHARS,
      **DROUTE)
label("—", 302, 36, 140, 16, name="det_to_name", size=11, color=MUTE, align="right", overflow="ellipsis",
      charset=TEXT_CHARS, **DROUTE)
add({"type": "progress", "name": "det_progress", "x": 150, "y": 16, "w": 180, "h": 4, "radius": 2, "value": 0,
     "bg_color": "#34424F", "fg_color": AMBER, **DROUTE})
label("", 38, 56, 200, 16, name="det_flown", size=11, font=MONO_BOLD, color=MUTE, charset=TEXT_CHARS, **DROUTE)
label("", 202, 56, 240, 16, name="det_left", size=11, font=MONO_BOLD, color=MUTE, align="right",
      charset=TEXT_CHARS, **DROUTE)
group("det_noroute", 38, 98, 404, 40, hidden=True, parent="details", radius=12, border_color="#22303C",
      border_width=1)
label("ROUTE UNKNOWN", 0, 0, 404, 40, size=11, bold=True, color=MUTE,
      align="center", parent_name="det_noroute")

add({"type": "container", "name": "look", "x": 34, "y": 172, "w": 412, "h": 156, "radius": 18,
     "bg_color": "#080C10", "border_color": "#16212B", "border_width": 1, **DET})
LOOK = {"parent_name": "look"}
add({"type": "image", "name": "dial", "bind": "dial", "x": 12, "y": 12, "w": 132, "h": 132,
     "image": "dial_placeholder.png", "codec": "lossless", **LOOK})
label("LOOK UP", 162, 18, 200, 14, size=10, bold=True, color=MUTE, **LOOK)
label("—", 162, 34, 240, 30, name="look_clock", size=22, font=MONO_BOLD, color=AMBER,
      charset=UPPER + DIGITS + " '", **LOOK)
label("—", 162, 64, 240, 26, name="look_elev", size=18, font=MONO_BOLD, charset=TEXT_CHARS + "°",
      **LOOK)
label("", 162, 94, 240, 18, name="look_cpa", size=12, color=MUTE, overflow="ellipsis", charset=TEXT_CHARS,
      **LOOK)
label("Clock positions from north", 162, 122, 240, 16, name="look_ref", size=11, color=DIM,
      charset=UPPER + UPPER.lower() + " ", **LOOK)

for i, (cap, name) in enumerate((("ALT", "det_alt"), ("GS", "det_gs"), ("V/S", "det_vs"),
                                 ("TRACK", "det_trk"), ("DIST", "det_dist"), ("BRG", "det_brg"),
                                 ("SQUAWK", "det_squawk"), ("REG", "det_reg"))):
    x, y = 38 + 104 * (i % 4), 340 + 46 * (i // 4)
    label(cap, x, y, 100, 14, size=10, bold=True, color=MUTE, **DET)
    label("—", x, y + 14, 102, 24, name=name, size=14 if name == "det_reg" else 17, font=MONO_BOLD,
          charset=VALUE_CHARS + "°" + UPPER + "-", **DET)
label("—", 90, 436, 300, 16, name="det_foot", size=11, font=MONO_BOLD, color=DIM, align="center",
      charset=TEXT_CHARS, **DET)

# --- shared page header --------------------------------------------------------
def page(name, title, back):
    group(name, 0, 0, 480, 480, hidden=True, parent=None, bg_color=BG)
    add({"type": "button", "name": back, "callback": back, "x": 62, "y": 18, "w": 44, "h": 44, "radius": 22,
         "bg_color": "#0B1116", "border_color": "#1C2630", "border_width": 1, "parent_name": name})
    label("\u2039", 62, 18, 44, 42, size=26, align="center", parent_name=name)
    label(title, 140, 18, 200, 44, size=15, bold=True, align="center", parent_name=name)


# --- nearby list (bar button or swipe left on the radar) ------------------------
# Row template: altitude swatch, callsign, "TYPE · FROM → TO · Airline", distance, altitude.
add({"type": "container", "name": "ac_row", "template": "ac_row", "x": 0, "y": 0, "w": 412, "h": 62, "bg_color": BG})
ROW = {"parent_name": "ac_row"}
# A tapped row arrives as the CALL of this button, with event->list / event->item set.
add({"type": "button", "callback": "nearby_pick", "x": 0, "y": 0, "w": 412, "h": 62, "bg_color": "#00000000",
     **ROW})
add({"type": "shape", "shape": "rect", "name": "swatch", "x": 0, "y": 12, "w": 4, "h": 38, "radius": 2,
     "bg_color": INK, "dynamic_color": True, **ROW})
add({"type": "label", "name": "cs", "x": 16, "y": 9, "w": 240, "h": 22, "text": "\u2014", "font": MONO_BOLD,
     "font_size": 16, "fg_color": INK, "font_charset": UPPER + DIGITS + "-\u2014", **ROW})
add({"type": "label", "name": "info", "x": 16, "y": 33, "w": 250, "h": 18, "text": "\u2014", "font_size": 12,
     "fg_color": MUTE, "overflow": "ellipsis", "font_charset": TEXT_CHARS + "\u2192", **ROW})
add({"type": "label", "name": "dist", "x": 270, "y": 9, "w": 142, "h": 22, "text": "\u2014", "font": MONO_BOLD,
     "font_size": 15, "fg_color": INK, "text_align": "right", "font_charset": VALUE_CHARS, **ROW})
add({"type": "label", "name": "alt", "x": 270, "y": 33, "w": 142, "h": 18, "text": "\u2014", "font": MONO_BOLD,
     "font_size": 11, "fg_color": MUTE, "text_align": "right", "font_charset": VALUE_CHARS, **ROW})
add({"type": "shape", "shape": "rect", "x": 0, "y": 61, "w": 412, "h": 1, "bg_color": "#111A22", **ROW})

page("list_page", "NEARBY", "list_back")
label("0", 354, 18, 60, 44, name="list_count", size=15, font=MONO_BOLD, color=MUTE, align="right",
      charset=DIGITS, parent_name="list_page")
add({"type": "list", "name": "nearby", "x": 34, "y": 72, "w": 412, "h": 408,
     "row_template": "ac_row", "item_height": 62, "item_count": 0, "parent_name": "list_page"})
group("list_empty", 40, 200, 400, 30, hidden=True, parent="list_page")
label("No aircraft in range", 0, 0, 400, 30, size=14, color=MUTE, align="center", parent_name="list_empty")

# --- settings ---------------------------------------------------------------------
# Fits 480 px without scrolling; the two-option rows share one line.
page("settings_page", "SETTINGS", "settings_back")
SET = {"parent_name": "settings_page"}
SEG_BG, SEG_ON = "#0B1116", "#1A2530"


def setting(title, y, value_name=None, value_charset=None):
    label(title, 38, y, 220, 20, size=13, bold=True, **SET)
    if value_name:
        label("\u2014", 242, y, 200, 20, name=value_name, size=13, font=MONO_BOLD, color=AMBER, align="right",
              charset=value_charset, **SET)


def slider(name, y, vmax, value):
    add({"type": "slider", "name": name, "callback": name, "x": 38, "y": y, "w": 404, "h": 36, "min": 0,
         "max": vmax, "value": value, "track_size": 6, "bg_color": SEG_ON, "fg_color": AMBER,
         "knob_color": INK, **SET})


def segmented(prefix, y, options, selected, x=38, w=404):
    add({"type": "container", "x": x, "y": y, "w": w, "h": 40, "radius": 14, "bg_color": SEG_BG,
         "border_color": "#16212B", "border_width": 1, **SET})
    x0, w = x, (w - 6 - 4 * (len(options) - 1)) // len(options)
    for i, text in enumerate(options):
        x = x0 + 3 + i * (w + 4)
        group(f"{prefix}_on_{i}", x, y + 3, w, 34, hidden=i != selected, parent="settings_page", radius=11,
              bg_color=SEG_ON)
        add({"type": "button", "name": f"{prefix}_{i}", "callback": f"{prefix}_{i}", "x": x, "y": y + 3, "w": w,
             "h": 34, "radius": 11, "bg_color": "#00000000", **SET})
        label(text, x, y + 3, w, 34, size=13, bold=True, align="center", **SET)


setting("Range", 70, "set_range_value", DIGITS + " NM")
slider("set_range", 90, 7, 3)
setting("Show above", 128, "set_alt_value", DIGITS + " FLGND")
slider("set_alt", 148, 35, 0)
setting("Labels", 186)
segmented("labels", 206, ("All", "Selected", "Off"), 0)
setting("Aircraft on ground", 252)
segmented("ground", 272, ("Show", "Hide"), 0, x=38, w=198)
label("Map up", 244, 252, 198, 20, size=13, bold=True, **SET)
segmented("mapup", 272, ("North", "Compass"), 0, x=244, w=198)
setting("Overhead alert", 318)
segmented("alert", 338, ("Off", "2 NM", "5 NM", "10 NM"), 2)
setting("Location", 386, "set_loc_value", "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 \u00b1\u2026.,-m")
label("\u2014", 38, 406, 404, 18, name="set_loc_coords", size=11, font=MONO_BOLD, color=MUTE,
      charset=DIGITS + " .,-\u00b7" + UPPER + UPPER.lower(), **SET)
# The whole location block is the "locate again" button (hint in the coords line).
add({"type": "button", "name": "relocate", "callback": "relocate", "x": 30, "y": 380, "w": 420, "h": 46,
     "radius": 12, "bg_color": "#00000000", **SET})
label("Traffic: adsb.lol (fallback adsb.fi) \u00b7 Routes: adsbdb.com", 38, 430, 404, 16, size=11,
      color=MUTE, align="center", **SET)
label("Positioning: BeaconDB \u00b7 Map: OurAirports", 38, 446, 404, 16, size=11, color=MUTE, align="center",
      **SET)
# Version in the header, right of the title (the bottom rows are full).
label("\u2014", 340, 18, 80, 44, name="set_version", size=11, font=MONO_BOLD, color=DIM, align="right",
      charset=DIGITS + ".v-" + UPPER.lower(), **SET)

# --- overhead alert toast (tap selects the aircraft; hidden after a few s) ------
group("toast", 50, 90, 380, 44, hidden=True, parent=None, radius=16, bg_color="#0B0F14F2",
      border_color="#5A4210", border_width=1)
label("\u2014", 12, 0, 356, 44, name="toast_text", size=13, align="center", overflow="ellipsis",
      charset=TEXT_CHARS, parent_name="toast")
add({"type": "button", "name": "toast_tap", "callback": "toast_tap", "x": 0, "y": 0, "w": 380, "h": 44,
     "radius": 16, "bg_color": "#00000000", "parent_name": "toast"})

# --- locating screen (boot and "locate again"), from the confirmed mockup --------
# Static rings stand in for the mockup's pulse; the steps are filled by the
# controller from the platform's status. Last object: drawn above everything.
group("locate", 0, 0, 480, 480, hidden=True, parent=None, bg_color=BG)
LOC = {"parent_name": "locate"}
label("PLANE SPOTTER", 90, 92, 300, 20, size=13, bold=True, color=MUTE, align="center", **LOC)
for d, alpha in ((120, "40"), (84, "80"), (48, "C0")):
    add({"type": "container", "x": 240 - d // 2, "y": 190 - d // 2, "w": d, "h": d, "radius": d // 2,
         "bg_color": "#00000000", "border_color": AMBER + alpha, "border_width": 2, **LOC})
add({"type": "container", "x": 234, "y": 184, "w": 12, "h": 12, "radius": 6, "bg_color": AMBER, **LOC})
STEP_NAMES = ("Wi-Fi connect", "Scan networks", "Wi-Fi position", "IP fallback", "Traffic feed")
for i, text in enumerate(STEP_NAMES):
    y = 270 + i * 28
    label(text, 70, y, 160, 24, size=13, font=MONO_BOLD, color=INK, **LOC)
    # DejaVu Bold: JetBrains Mono has no check / cross marks.
    label("\u2026", 230, y, 180, 24, name=f"loc_s{i}", size=13, bold=True, color=MUTE, align="right",
          charset="\u2026\u2713\u2715\u2014 " + UPPER + UPPER.lower() + DIGITS + "\u00b1.,-/", **LOC)

scene = {
    "screen": "radar",
    "w": 480,
    "h": 480,
    "screen_bg": BG,
    "font": REGULAR,
    "default_font_size": 14,
    "swipe": False,
    "objects": objects,
}

UI.mkdir(parents=True, exist_ok=True)
(UI / "main.json").write_text(json.dumps(scene, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
png(UI / "radar_placeholder.png", 480, 480, (4, 7, 10))
png(UI / "dial_placeholder.png", 132, 132, (8, 12, 16))
print(f"wrote {UI / 'main.json'} ({len(objects)} objects)")
