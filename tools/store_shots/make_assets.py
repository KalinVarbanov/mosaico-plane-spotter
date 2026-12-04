# SPDX-License-Identifier: Apache-2.0
"""Compose the Plane Spotter store images (1920x1080) and the 64x64 icon.

Inputs: a folder of 480x480 simulator canvas captures (see README.md):
  radar, selected, details, list, settings, compass, compass_toast (.png)
Fonts: Segoe UI (segoeui.ttf, segoeuib.ttf, segoeuil.ttf from C:/Windows/Fonts).

Usage: python make_assets.py <capture-dir> <out-dir> <regular.ttf> <bold.ttf> <light.ttf>
"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter, ImageFont

W, H = 1920, 1080
SCREEN = 480
CORNER_R = 60          # physical panel corner radius (native pixels)
SS = 4                 # supersampling for masks
BG = (4, 8, 12)        # the app's scope background, slightly lifted
TEXT = (232, 237, 242)
DIM = (150, 162, 174)
AMBER = (255, 176, 32)
CYAN = (90, 200, 230)


class Fonts:
    def __init__(self, regular, bold, light):
        self.paths = {"r": regular, "b": bold, "l": light}

    def __call__(self, kind, size):
        return ImageFont.truetype(self.paths[kind], size)


def rounded_mask(w, h, r):
    big = Image.new("L", (w * SS, h * SS), 0)
    ImageDraw.Draw(big).rounded_rectangle((0, 0, w * SS - 1, h * SS - 1), r * SS, fill=255)
    return big.resize((w, h), Image.LANCZOS)


def background(glows=()):
    img = Image.new("RGBA", (W, H), BG + (255,))
    layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    for box, colour in glows:
        d.ellipse(box, fill=colour)
    img.alpha_composite(layer.filter(ImageFilter.GaussianBlur(190)))
    # Faint dot grid, as on the scope.
    dots = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    dd = ImageDraw.Draw(dots)
    for y in range(12, H, 24):
        for x in range(12, W, 24):
            dd.point((x, y), fill=(40, 56, 70, 120))
    img.alpha_composite(dots)
    return img


def shadow_paste(canvas, img, xy, blur=28, offset=20, alpha=170):
    sh = Image.new("RGBA", (img.width + 4 * blur, img.height + 4 * blur), (0, 0, 0, 0))
    a = img.getchannel("A").point(lambda v: v * alpha // 255)
    sh.paste((0, 0, 0, 255), (2 * blur, 2 * blur), a)
    canvas.alpha_composite(sh.filter(ImageFilter.GaussianBlur(blur)), (xy[0] - 2 * blur, xy[1] - 2 * blur + offset))
    canvas.alpha_composite(img, xy)


def device(screen_img, size):
    """The screen on a dark device face with a thin rim (bezel scales with size)."""
    pad = max(12, size * 30 // SCREEN)
    body = size + 2 * pad
    r_screen = CORNER_R * size // SCREEN
    face = Image.new("RGBA", (body * SS, body * SS), (0, 0, 0, 0))
    fd = ImageDraw.Draw(face)
    fd.rounded_rectangle((0, 0, body * SS - 1, body * SS - 1), (r_screen + pad) * SS, fill=(20, 24, 28, 255),
                         outline=(58, 66, 74, 255), width=3 * SS)
    out = face.resize((body, body), Image.LANCZOS)
    scr = screen_img.convert("RGBA").resize((size, size), Image.LANCZOS)
    scr.putalpha(rounded_mask(size, size, r_screen))
    out.alpha_composite(scr, (pad, pad))
    return out


def text(d, xy, s, font, fill, anchor="la"):
    d.text(xy, s, font=font, fill=fill, anchor=anchor)


def caption(d, f, x, y, title, body, width_anchor="ma"):
    text(d, (x, y), title, f("b", 34), TEXT, width_anchor)
    text(d, (x, y + 48), body, f("r", 25), DIM, width_anchor)


def headline(img, f, title, sub, y=70):
    d = ImageDraw.Draw(img)
    text(d, (W // 2, y), title, f("b", 64), TEXT, "ma")
    text(d, (W // 2, y + 88), sub, f("l", 34), DIM, "ma")


def load(cap, name):
    return Image.open(cap / f"{name}.png").convert("RGB")


def cover(cap, f, out):
    img = background([((900, 80, 1900, 1080), (255, 176, 32, 46)), ((-200, 500, 700, 1300), (60, 160, 220, 40))])
    hero = device(load(cap, "radar"), 760)
    shadow_paste(img, hero, (W - hero.width - 140, (H - hero.height) // 2))
    d = ImageDraw.Draw(img)
    x = 150
    text(d, (x, 300), "PLANE SPOTTER", f("b", 30), AMBER)
    text(d, (x, 350), "Every aircraft", f("b", 92), TEXT)
    text(d, (x, 460), "around you, live.", f("b", 92), TEXT)
    for i, line in enumerate(("Radar scope, routes and where to look in the sky",
                              "on the ESP-Mosaico. Real ADS-B data, aviation units.")):
        text(d, (x, 610 + i * 46), line, f("r", 32), DIM)
    chips = ("NM", "FL / ft", "kt", "fpm", "\u00b0T")
    cx = x
    for c in chips:
        w = int(d.textlength(c, font=f("b", 26))) + 36
        d.rounded_rectangle((cx, 760, cx + w, 806), 23, outline=(70, 84, 96), width=2)
        text(d, (cx + w // 2, 783), c, f("b", 26), TEXT, "mm")
        cx += w + 14
    img.convert("RGB").save(out / "cover.jpg", quality=92)


def pair(cap, f, out, name, title, sub, left, right):
    img = background([((200, 300, 900, 1100), (60, 160, 220, 34)), ((1000, 300, 1700, 1100), (255, 176, 32, 34))])
    headline(img, f, title, sub)
    size = 600
    gap = 140
    x0 = (W - 2 * size - gap) // 2 - 30
    d = ImageDraw.Draw(img)
    for i, (shot, cap_title, cap_body) in enumerate((left, right)):
        dev = device(load(cap, shot), size)
        x = x0 + i * (size + gap)
        shadow_paste(img, dev, (x, 270))
        caption(d, f, x + dev.width // 2, 270 + dev.height + 34, cap_title, cap_body)
    img.convert("RGB").save(out / name)


def feature(cap, f, out, name, shot, kicker, title_lines, points, device_right=False):
    """One large device on one side, a headline and three explained points on the other."""
    img = background([((-150, 150, 900, 1150), (255, 176, 32, 40)), ((1100, 500, 2000, 1300), (60, 160, 220, 30))])
    dev = device(load(cap, shot), 820)
    dev_x = W - dev.width - 110 if device_right else 110
    shadow_paste(img, dev, (dev_x, (H - dev.height) // 2))
    d = ImageDraw.Draw(img)
    x = 150 if device_right else 110 + dev.width + 110
    y = 190
    text(d, (x, y), kicker, f("b", 28), AMBER)
    y += 50
    for line in title_lines:
        text(d, (x, y), line, f("b", 70), TEXT)
        y += 84
    y += 40
    for head, body in points:
        d.rounded_rectangle((x, y + 6, x + 6, y + 82), 3, fill=AMBER)
        text(d, (x + 30, y), head, f("b", 34), TEXT)
        text(d, (x + 30, y + 48), body, f("r", 27), DIM)
        y += 130
    img.convert("RGB").save(out / name)


def trio(cap, f, out, name, title, sub, shots):
    img = background([((-100, 400, 800, 1200), (60, 160, 220, 30)), ((1100, 400, 2000, 1200), (255, 176, 32, 30))])
    headline(img, f, title, sub)
    size = 470
    gap = 90
    x0 = (W - 3 * (size + 2 * 14) - 2 * gap) // 2
    d = ImageDraw.Draw(img)
    for i, (shot, cap_title, cap_body) in enumerate(shots):
        dev = device(load(cap, shot), size)
        x = x0 + i * (dev.width + gap)
        shadow_paste(img, dev, (x, 300))
        caption(d, f, x + dev.width // 2, 300 + dev.height + 34, cap_title, cap_body)
    img.convert("RGB").save(out / name)


def icon(out):
    """64x64 icon: amber aircraft on the scope rings."""
    s = 64 * SS
    im = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((0, 0, s - 1, s - 1), 14 * SS, fill=BG + (255,))
    c = s / 2
    for r, a in ((26, 110), (17, 90), (8, 80)):
        d.ellipse((c - r * SS, c - r * SS, c + r * SS, c + r * SS), outline=(70, 110, 130, a), width=SS + 1)
    # Aircraft, nose up-right, built from simple polygons (fuselage, wings, tail).
    k = SS
    plane = [(0, -15), (2, -11), (2, -3), (13, 4), (13, 7), (2, 3), (2, 10), (6, 13), (6, 15), (0, 13.5),
             (-6, 15), (-6, 13), (-2, 10), (-2, 3), (-13, 7), (-13, 4), (-2, -3), (-2, -11)]
    import math
    ang = math.radians(40)
    pts = [(c + k * (x * math.cos(ang) - y * math.sin(ang)) * 1.15, c + k * (x * math.sin(ang) + y * math.cos(ang)) * 1.15)
           for x, y in plane]
    d.polygon(pts, fill=AMBER + (255,))
    im.resize((64, 64), Image.LANCZOS).save(out / "icon_64.png", optimize=True)


def main():
    cap, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    f = Fonts(*sys.argv[3:6])
    cover(cap, f, out)
    feature(cap, f, out, "02_select.png", "selected", "TAP AN AIRCRAFT", ("Who is that", "up there?"),
            (("Callsign, airline and type", "Registration and full aircraft name"),
             ("Route with progress", "From and to, NM flown and time left"),
             ("Live flight data", "FL, kt, fpm and NM; swipe through the traffic")),
            device_right=True)
    feature(cap, f, out, "03_look_up.png", "details", "LOOK UP", ("Know where", "to look"),
            (("Clock position", "From north, with the aircraft on a dial"),
             ("Elevation", "Degrees above the horizon from your position"),
             ("Closest approach", "Now, or how many minutes until it comes closest")))
    pair(cap, f, out, "04_compass.png", "Turn the board, the map turns",
         "Compass mode with true heading, and a vibration when an aircraft passes overhead",
         ("compass", "Compass mode", "Self-calibrating, headings in \u00b0T"),
         ("compass_toast", "Overhead alert", "2, 5 or 10 NM, tap to select"))
    trio(cap, f, out, "05_list_settings.png", "Nearby, sorted by distance", "Everything set on the touch screen, saved on the board",
         (("list", "Nearby list", "Closest first, tap to select"),
          ("radar", "Live radar", "Real ADS-B data from adsb.lol"),
          ("settings", "Settings", "Range, filters, labels, map up, alert")))
    icon(out)
    print("written to", out)


if __name__ == "__main__":
    main()
