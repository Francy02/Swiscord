#!/usr/bin/env python3
"""The small copies of the GIFs, from the beginning of their files.

Run with: python3 tests/test_gif.py   (Pillow makes and checks them)
"""
import random
import struct
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MAIN = r'''
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include "gif.hpp"
using namespace Discord;

static std::string slurp(const char *name) { std::ifstream f(name, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }

int main(int, char **argv) {
  const std::string data = slurp(argv[2]);
  if (!strcmp(argv[1], "decode")) {
    Photograph out;
    const bool good = decode_gif(data, 480, 480, out);
    std::ofstream f(argv[3], std::ios::binary);
    if (good) { assert(out.pixels.size() == size_t(out.width) * out.height); f.write(reinterpret_cast<const char *>(out.pixels.data()), out.bytes()); }
    else assert(out.pixels.empty());
    return 0;
  }
  // Damaged, in many ways and cut anywhere: whatever comes out, memory is safe.
  unsigned seed = atoi(argv[3]); int good = 0;
  const auto next = [&seed] { return seed = seed * 1664525u + 1013904223u, seed >> 8; };
  for (int i = 0; i < atoi(argv[4]); ++i) {
    std::string bad = data;
    for (unsigned k = 0, n = next() % 6; k <= n; ++k) bad[next() % (next() % 3 ? bad.size() : 60)] = char(next());
    if (next() % 2) bad.resize(next() % bad.size());
    // Without room at the end, for the address sanitizer.
    const std::string exact(bad.data(), bad.size());
    Photograph out;
    if (decode_gif(exact, 480, 480, out)) { ++good; assert(out.width <= 480 && out.height <= 480 && out.pixels.size() == size_t(out.width) * out.height); }
  }
  printf("%d", good);
}
'''


def scene(size, seed):
    from PIL import Image, ImageDraw
    rnd = random.Random(seed)
    image = Image.linear_gradient("L").resize(size).convert("RGB")
    draw = ImageDraw.Draw(image)
    for _ in range(14):
        x, y = rnd.randrange(size[0]), rnd.randrange(size[1])
        draw.ellipse([x, y, x + size[0] // 4, y + size[1] // 4], fill=tuple(rnd.randrange(256) for _ in range(3)))
    return image


with tempfile.TemporaryDirectory(prefix="swiscord-gif-") as temp:
    temp = Path(temp)
    (temp / "main.cpp").write_text(MAIN)
    subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-O2", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I" + str(ROOT / "ui/src"),
                    str(temp / "main.cpp"), str(ROOT / "ui/src/gif.cpp"), "-o", str(temp / "gif")], check=True)
    out = temp / "out.raw"

    def decode(data):
        (temp / "in.gif").write_bytes(data)
        subprocess.run([str(temp / "gif"), "decode", str(temp / "in.gif"), str(out)], check=True)
        raw = out.read_bytes()
        return struct.unpack(f"<{len(raw) // 2}H", raw)

    assert decode(b"") == decode(b"GIF89a") == decode(b"\xff\xd8\xff\xe0" * 9) == decode(b"GIF89a" + bytes(40)) == ()
    try:
        from io import BytesIO
        from PIL import Image
    except ImportError:
        print("GIF: Pillow is missing, only the refusals were tried")
        raise SystemExit

    def gif(image, mixed=True, colors=256, more=(), **options):
        data = BytesIO()
        small = [i.quantize(colors, dither=Image.Dither.NONE) for i in (image, *more)]
        small[0].save(data, "GIF", interlace=int(mixed), save_all=bool(more), append_images=small[1:], **options)
        return data.getvalue()

    def start(data):  # of what comes after the colors
        return 13 + (3 * (2 << (data[10] & 7)) if data[10] & 0x80 else 0)

    def right(data):
        return [r >> 3 | g >> 2 << 5 | b >> 3 << 11 for r, g, b in Image.open(BytesIO(data)).convert("RGB").getdata()]

    def far(mine, image):
        total = 0
        for value, (r, g, b) in zip(mine, image):
            total += abs((value & 31) * 8 - r) + abs((value >> 5 & 63) * 4 - g) + abs((value >> 11) * 8 - b)
        return total / len(mine) / 3

    # Exactly the same points, whatever the order of the lines and how many colors.
    for size in ((220, 123), (165, 293), (1, 1), (8, 8), (7, 5), (33, 17), (480, 28), (3, 480)):
        for mixed in (True, False):
            for colors in (2, 3, 16, 256):
                data = gif(scene(size, size[0]), mixed, colors)
                assert min(size) < 16 or bool(data[data.index(b",", start(data)) + 9] & 0x40) == mixed
                assert list(decode(data)) == right(data), (size, mixed, colors)
    # Too many points for the codes: they stay as they are until told otherwise.
    noise = Image.frombytes("RGB", (300, 300), random.Random(5).randbytes(270000))
    assert list(decode(gif(noise))) == right(gif(noise))
    # Only the first of those that move.
    moving = gif(scene((220, 160), 1), more=[scene((220, 160), 2), scene((220, 160), 3)], duration=80)
    assert list(decode(moving)) == right(moving)
    # Half of the file is a whole picture, close to the real one. A quarter is not enough, nor half of one without mixed lines.
    whole = scene((220, 160), 4)
    data = gif(whole)
    points = list(whole.getdata())
    exact = far(decode(data), points)
    head = start(data)
    for part, limit in ((0.99, 1), (0.75, 3), (0.55, 5)):
        mine = decode(data[:head + int((len(data) - head) * part)])
        assert len(mine) == 220 * 160 and far(mine, points) < exact + limit, (part, far(mine, points), exact)
    assert decode(data[:head + (len(data) - head) // 6]) == () == decode(gif(whole, mixed=False)[:-900])
    # The points that are not there show the color of the window. The first one may cover only a part, even outside.
    empty = Image.new("P", (40, 40), 7)
    empty.putpalette([9] * 768)
    clear = BytesIO()
    empty.save(clear, "GIF", transparency=7)
    assert set(decode(clear.getvalue())) == {0x3165}
    data = bytearray(gif(scene((40, 40), 6)))
    at = data.index(b",", start(data))
    data[at + 1] = 20
    data[at + 3] = 30
    mine = decode(bytes(data))
    assert len(mine) == 1600 and mine[0] == mine[29 * 40 + 39] == mine[39 * 40 + 19] == 0x3165 and mine[30 * 40 + 20] != 0x3165
    # Larger than expected.
    assert decode(gif(scene((481, 20), 1))) == () == decode(gif(scene((20, 481), 1)))
    for seed, options in enumerate(({}, {"mixed": False}, {"colors": 4})):
        (temp / "in.gif").write_bytes(gif(scene((90, 70), 8), **options))
        good = int(subprocess.run([str(temp / "gif"), "break", str(temp / "in.gif"), str(seed + 1), "3000"], check=True, capture_output=True, text=True).stdout)
        assert good > 100, good
    print("GIF: the first picture, also from half of the file, and damaged ones tests passed")
