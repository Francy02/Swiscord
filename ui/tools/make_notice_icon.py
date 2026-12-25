#!/usr/bin/env python3
"""The icon of our notices for Ultrahand, from logo.png: 50x50 RGBA, white with
nothing around, as the first button of the panel.

Writes assets/swiscord.rgba, which goes to
/config/ultrahand/assets/notifications/swiscord.rgba
"""
from pathlib import Path

from PIL import Image, ImageChops

HERE = Path(__file__).resolve().parent
SIZE, SHARE = 50, 0.92

if __name__ == "__main__":
    logo = Image.open(HERE / "logo.png").convert("RGBA")
    # Only the red parts: the inside of the logo is white, not empty.
    red = logo.getchannel("G").point([min(255, (255 - g) * 255 // 199) for g in range(256)])
    shape = ImageChops.multiply(red, logo.getchannel("A"))
    shape = shape.crop(shape.getbbox())
    shape.thumbnail((round(SIZE * 8 * SHARE),) * 2, Image.LANCZOS)
    big = Image.new("L", (SIZE * 8, SIZE * 8), 0)
    big.paste(shape, ((big.width - shape.width) // 2, (big.height - shape.height) // 2))
    icon = Image.new("RGBA", (SIZE, SIZE), (255, 255, 255, 255))
    icon.putalpha(big.resize((SIZE, SIZE), Image.LANCZOS))
    (HERE.parent / "assets/swiscord.rgba").write_bytes(icon.tobytes())
