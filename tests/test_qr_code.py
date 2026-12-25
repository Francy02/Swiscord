#!/usr/bin/env python3
"""The code for the phone, read back by another program written from the standard.

Run with: python3 tests/test_qr_code.py [--png folder]
"""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SIZE = 37
CHECKS = r'''
#include "qr_code.hpp"
#include <cassert>
#include <cstdio>
int main(int argc, char **argv) {
  static Discord::QrCode code;
  assert(!code.make(std::string(85, 'x')));
  for (int i = 1; i < argc; ++i) {
    assert(code.make(argv[i]));
    for (int y = 0; y < code.size; ++y) for (int x = 0; x < code.size; ++x) putchar(code.dark(x, y) ? '1' : '0');
    putchar('\n');
  }
}
'''
MASKS = [lambda r, c: (r + c) % 2, lambda r, c: r % 2, lambda r, c: c % 3, lambda r, c: (r + c) % 3,
         lambda r, c: (r // 2 + c // 3) % 2, lambda r, c: r * c % 2 + r * c % 3,
         lambda r, c: (r * c % 2 + r * c % 3) % 2, lambda r, c: ((r + c) % 2 + r * c % 3) % 2]
POWER, LOG = [1] * 255, {}
for i in range(255):
    if i:
        POWER[i] = POWER[i - 1] * 2 ^ (0x11D if POWER[i - 1] >= 128 else 0)
    LOG[POWER[i]] = i


def read(grid):
    dark = lambda r, c: grid[r * SIZE + c] == "1"
    # The two copies of the format, in the order of the figure in the standard.
    first = [(8, c) for c in (0, 1, 2, 3, 4, 5, 7, 8)] + [(r, 8) for r in (7, 5, 4, 3, 2, 1, 0)]
    second = [(SIZE - 1 - i, 8) for i in range(7)] + [(8, SIZE - 8 + i) for i in range(8)]
    copies = [int("".join(str(int(dark(*at))) for at in where), 2) for where in (first, second)]
    assert copies[0] == copies[1], copies
    # The standard lists the results of the masks for correction M.
    known = [0x5412, 0x5125, 0x5E7C, 0x5B4B, 0x45F9, 0x40CE, 0x4F97, 0x4AA0]
    mask = known.index(copies[0])
    assert dark(SIZE - 8, 8)
    fixed = lambda r, c: (r < 9 and c < 9 or r < 9 and c >= SIZE - 8 or r >= SIZE - 8 and c < 9 or r == 6 or c == 6
                          or 28 <= r <= 32 and 28 <= c <= 32)
    for r, c in ((0, 0), (0, SIZE - 7), (SIZE - 7, 0)):
        rows = ["".join(str(int(dark(r + y, c + x))) for x in range(7)) for y in range(7)]
        assert rows == ["1111111", "1000001", "1011101", "1011101", "1011101", "1000001", "1111111"]
    assert all(dark(6, i) == dark(i, 6) == (i % 2 == 0) for i in range(8, SIZE - 8))
    assert ["".join(str(int(dark(28 + y, 28 + x))) for x in range(5)) for y in range(5)] == ["11111", "10001", "10101", "10001", "11111"]
    bits, column, up = [], SIZE - 1, True
    while column > 0:
        if column == 6:
            column -= 1
        for r in (range(SIZE - 1, -1, -1) if up else range(SIZE)):
            for c in (column, column - 1):
                if not fixed(r, c):
                    bits.append(int(dark(r, c)) ^ (MASKS[mask](r, c) == 0))
        column, up = column - 2, not up
    assert len(bits) == 134 * 8 + 7
    words = [int("".join(map(str, bits[i * 8:i * 8 + 8])), 2) for i in range(134)]
    message = []
    for block in range(2):
        data, repair = words[block:86:2], words[86 + block::2]
        assert (len(data), len(repair)) == (43, 24)
        # Without errors the polynomial is zero in the first 24 powers of 2.
        for power in range(24):
            value = 0
            for word in data + repair:
                value = (POWER[(LOG[value] + power) % 255] if value else 0) ^ word
            assert value == 0, (block, power)
        message += data
    stream = "".join(f"{word:08b}" for word in message)
    assert stream[:4] == "0100"
    length = int(stream[4:12], 2)
    return bytes(int(stream[12 + i * 8:20 + i * 8], 2) for i in range(length)).decode(), mask


texts = ["https://discord.com/ra/UZ0-kOVzXDZTFVV5_QlpURSO2BQHrtkKWHNpIGoDI0k", "a", "x" * 84] + [
    f"https://discord.com/ra/{i * 7919:043d}" for i in range(60)]
with tempfile.TemporaryDirectory(prefix="swiscord-qr-") as temp:
    temp = Path(temp)
    (temp / "qr.cpp").write_text(CHECKS)
    subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", f"-I{ROOT / 'ui/src'}",
                    str(temp / "qr.cpp"), str(ROOT / "ui/src/qr_code.cpp"), "-o", str(temp / "qr")], check=True)
    grids = subprocess.run([str(temp / "qr"), *texts], check=True, capture_output=True, text=True).stdout.split()
masks = set()
for text, grid in zip(texts, grids, strict=True):
    found, mask = read(grid)
    assert found == text, (found, text)
    masks.add(mask)
assert len(masks) > 4, masks
if "--png" in sys.argv:
    from PIL import Image
    image = Image.new("L", (SIZE + 8, SIZE + 8), 255)
    for i, square in enumerate(grids[0]):
        image.putpixel((4 + i % SIZE, 4 + i // SIZE), 0 if square == "1" else 255)
    image.resize(((SIZE + 8) * 7,) * 2, Image.NEAREST).save(Path(sys.argv[sys.argv.index("--png") + 1]) / "qr.png")
print("QR code: tests passed")
