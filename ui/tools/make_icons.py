#!/usr/bin/env python3
"""Draws the app's icons (24x24 units) into src/icons.inc as alpha masks.

Run again after changing a shape: python3 ui/tools/make_icons.py
"""
import math
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFont

SIZE, SS = 72, 8
U = SIZE * SS / 24


class Pen:
    def __init__(self):
        self.image = Image.new("L", (SIZE * SS, SIZE * SS), 0)
        self.draw = ImageDraw.Draw(self.image)

    def box(self, x0, y0, x1, y1, r=0, on=255):
        self.draw.rounded_rectangle([x0 * U, y0 * U, x1 * U, y1 * U], r * U, fill=on)
        return self

    def dot(self, x, y, r, on=255):
        self.draw.ellipse([(x - r) * U, (y - r) * U, (x + r) * U, (y + r) * U], fill=on)
        return self

    def poly(self, points, on=255):
        self.draw.polygon([(x * U, y * U) for x, y in points], fill=on)
        return self

    def line(self, points, width, on=255):
        points = [(x * U, y * U) for x, y in points]
        self.draw.line(points, fill=on, width=round(width * U), joint="curve")
        for x, y in (points[0], points[-1]):
            r = width * U / 2
            self.draw.ellipse([x - r, y - r, x + r, y + r], fill=on)
        return self

    def arc(self, x, y, r, start, end, width, on=255):
        steps = [math.radians(start + (end - start) * i / 40) for i in range(41)]
        return self.line([(x + r * math.cos(a), y + r * math.sin(a)) for a in steps], width, on)


def slash(pen):
    pen.line([(4.4, 2.2), (22.4, 20.2)], 2.4, 0)
    return pen.line([(2.8, 3), (21, 21.2)], 2.2)


def mic():
    return (Pen().box(8, 2, 16, 14.5, 4).arc(12, 10.5, 7, 0, 180, 2)
            .line([(12, 17.5), (12, 20.6)], 2).line([(8.6, 21), (15.4, 21)], 2))


def headset():
    return (Pen().arc(12, 12, 9, 180, 360, 2.2).box(2, 12, 8, 21, 2.2).box(16, 12, 22, 21, 2.2))


def speaker():
    return (Pen().poly([(3, 9), (7, 9), (12.4, 4), (12.4, 20), (7, 15), (3, 15)]).box(2.4, 8.6, 6, 15.4, 1)
            .arc(12.4, 12, 4.2, -52, 52, 2).arc(12.4, 12, 8.2, -52, 52, 2))


def speaker_off():
    pen = Pen().poly([(3, 9), (7, 9), (12.4, 4), (12.4, 20), (7, 15), (3, 15)]).box(2.4, 8.6, 6, 15.4, 1)
    return pen.line([(15.6, 9), (21.6, 15)], 2.2).line([(21.6, 9), (15.6, 15)], 2.2)


def gear():
    pen = Pen().dot(12, 12, 7.6)
    for i in range(8):
        a = math.radians(i * 45)
        c, s = math.cos(a), math.sin(a)
        corners = [(6.4, -2.3), (10.6, -1.6), (10.6, 1.6), (6.4, 2.3)]
        pen.poly([(12 + x * c - y * s, 12 + x * s + y * c) for x, y in corners])
    return pen.dot(12, 12, 3.4, 0)


def hangup():
    pen = Pen().arc(12, 19.6, 11, 218, 322, 4.6)
    pen.box(1.4, 11, 7.2, 16.2, 1.8).box(16.8, 11, 22.6, 16.2, 1.8)
    return pen


def phone():
    """The same handset, ready to be picked up."""
    pen = hangup()
    pen.image = pen.image.rotate(135, Image.BICUBIC)
    return pen


def screen():
    pen = Pen().box(2, 3.4, 22, 17.6, 2.4).box(7.4, 19, 16.6, 21, 1)
    return pen.poly([(12, 5.8), (16.4, 10.4), (13.3, 10.4), (13.3, 15), (10.7, 15), (10.7, 10.4), (7.6, 10.4)], 0)


def signal():
    return Pen().dot(5, 19, 2.2).arc(5, 19, 7, -90, 0, 2.6).arc(5, 19, 13, -90, 0, 2.6)


def logo():
    """Our own logo: the red parts of logo.png, the rest is transparent."""
    r, g, b, a = Image.open(Path(__file__).parent / "logo.png").convert("RGBA").split()
    red = ImageChops.multiply(a, ImageChops.subtract(r, g).point(lambda v: min(255, v * 255 // 199)))
    red = red.crop(red.getbbox())
    pen, size = Pen(), round(23 * U)
    red.thumbnail((size, size), Image.LANCZOS)
    pen.image.paste(red, ((SIZE * SS - red.width) // 2, (SIZE * SS - red.height) // 2))
    return pen


def gif():
    pen = Pen().box(1.4, 4.6, 22.6, 19.4, 3.4)
    font = ImageFont.truetype(str(Path(__file__).resolve().parents[1] / "assets/Inter-700.ttf"), round(10.4 * U))
    pen.draw.text((12 * U, 12 * U), "GIF", fill=0, font=font, anchor="mm")
    return pen


ICONS = {
    "Mic": mic, "MicOff": lambda: slash(mic()),
    "Headset": headset, "HeadsetOff": lambda: slash(headset()),
    "Speaker": speaker, "SpeakerOff": speaker_off, "Gear": gear, "Hangup": hangup, "Screen": screen,
    "Signal": signal,
    "ChevronDown": lambda: Pen().line([(6, 9), (12, 15), (18, 9)], 2.6),
    "ChevronRight": lambda: Pen().line([(9, 6), (15, 12), (9, 18)], 2.6),
    "Check": lambda: Pen().line([(5, 12.5), (10, 17.5), (19, 7)], 3),
    "Close": lambda: Pen().line([(5.5, 5.5), (18.5, 18.5)], 2.4).line([(18.5, 5.5), (5.5, 18.5)], 2.4),
    "Logo": logo,
    "Hash": lambda: Pen().line([(9.6, 3.5), (7.4, 20.5)], 2.2).line([(16.6, 3.5), (14.4, 20.5)], 2.2)
        .line([(4, 8.6), (20.6, 8.6)], 2.2).line([(3.4, 15.4), (20, 15.4)], 2.2),
    "Send": lambda: Pen().poly([(3, 3.4), (22, 12), (3, 20.6), (5.2, 13.4), (13, 12), (5.2, 10.6)]),
    "Backspace": lambda: Pen().poly([(1.6, 12), (8, 5), (22.4, 5), (22.4, 19), (8, 19)])
        .line([(11, 9), (17, 15)], 2, 0).line([(17, 9), (11, 15)], 2, 0),
    "Shift": lambda: Pen().poly([(12, 3), (21, 12.4), (16, 12.4), (16, 20), (8, 20), (8, 12.4), (3, 12.4)]),
    "Back": lambda: Pen().line([(11, 5), (4, 12), (11, 19)], 2.6).line([(4, 12), (20.5, 12)], 2.6),
    "Phone": phone,
    "Picture": lambda: Pen().box(2.4, 4, 21.6, 20, 2.6).box(4.4, 6, 19.6, 18, 1, 0).dot(8.4, 9.6, 1.9)
        .poly([(4.4, 18), (10.4, 12), (13, 14.6), (15.6, 11.4), (19.6, 16), (19.6, 18)]),
    "Play": lambda: Pen().poly([(7, 4), (20, 12), (7, 20)]),
    "Gif": gif,
    "Search": lambda: Pen().dot(10, 10, 7.4).dot(10, 10, 4.9, 0).line([(15, 15), (20.6, 20.6)], 2.8),
}

if __name__ == "__main__":
    root = Path(__file__).resolve().parents[1]
    out = ["// Generated by ui/tools/make_icons.py\n",
           f"constexpr int icon_pixels = {SIZE};\n",
           f"const uint8_t icon_masks[{len(ICONS)}][icon_pixels * icon_pixels] = {{\n"]
    for name, make in ICONS.items():
        data = make().image.resize((SIZE, SIZE), Image.BOX).tobytes()
        out.append("{" + ",".join(map(str, data)) + f"}},  // {name}\n")
    (root / "src/icons.inc").write_text("".join(out) + "};\n", newline="\n")
    (root / "src/icon_names.inc").write_text("".join(f"{name},\n" for name in ICONS), newline="\n")
