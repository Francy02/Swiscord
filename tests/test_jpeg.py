#!/usr/bin/env python3
"""The small JPEG decoder of the chat pictures, against Pillow and broken files.

Run with: python3 tests/test_jpeg.py  (the colors need Pillow)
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
#include <cstring>
#include <cstdio>
#include <fstream>
#include <iterator>
#include "jpeg.hpp"
#include <sys/mman.h>
#include <new>
// Every piece of memory ends where the program may not go: one step beyond, in
// reading too, and it stops.
constexpr size_t edge = 65536;
size_t whole(size_t size) { return (size + edge - 1) / edge * edge + edge; }
void *operator new(size_t size) {
  const size_t room = whole(size + 16);
  char *place = static_cast<char *>(mmap(nullptr, room, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  if (place == MAP_FAILED || mprotect(place + room - edge, edge, PROT_NONE)) abort();
  char *data = place + room - edge - size;
  std::memset(place, 0xA5, 16);
  reinterpret_cast<size_t *>(place)[0] = room;
  return data;
}
void operator delete(void *data) noexcept {
  if (!data) return;
  // The start is at a multiple of the edge, at least 16 bytes before.
  char *place = reinterpret_cast<char *>((reinterpret_cast<uintptr_t>(data) - 16) / edge * edge);
  while (reinterpret_cast<size_t *>(place)[1] != 0xA5A5A5A5A5A5A5A5u) place -= edge;
  munmap(place, reinterpret_cast<size_t *>(place)[0]);
}
void operator delete(void *data, size_t) noexcept { operator delete(data); }
using namespace Discord;
std::string load(const std::string &path) { std::ifstream f(path, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
// decode IN OUT: the pixels, or nothing. break IN SEED COUNT: damages it.
int main(int argc, char **argv) {
  const std::string data = load(argv[2]);
  Photograph photo;
  if (std::string(argv[1]) == "kind") { puts(jpeg_kind(data).c_str()); return 0; }
  if (std::string(argv[1]) == "shrink") {  // against the plain way to do it
    for (const auto &size : {std::pair{320, 180}, {33, 17}, {1, 1}, {300, 7}}) for (const auto &to : {std::pair{204, 114}, {299, 168}, {320, 180}, {500, 500}, {16, 9}, {1, 1}}) {
      Photograph image; image.width = size.first; image.height = size.second; unsigned seed = 7;
      for (int i = 0; i < image.width * image.height; ++i) { seed = seed * 1664525u + 1013904223u; image.pixels.push_back(uint16_t(i / image.width % 9 < 4 ? seed >> 9 : i * 13)); }
      const Photograph out = shrink(image, to.first, to.second); const int w = std::min(to.first, image.width), h = std::min(to.second, image.height);
      assert(out.width == w && out.height == h && out.pixels.size() == size_t(w) * h); if (w == image.width && h == image.height) assert(out.pixels == image.pixels);
      const auto cover = [](int at, int count, int all, int which) { return std::max(0., std::min((at + 1.) * all / count, which + 1.) - std::max(double(at) * all / count, double(which))); };
      for (int y = 0; y < h; y += 1 + h / 9) for (int x = 0; x < w; x += 1 + w / 9) { double sum[3] = {}, whole = 0;
        for (int v = 0; v < image.height; ++v) for (int u = 0; u < image.width; ++u) if (const double part = cover(x, w, image.width, u) * cover(y, h, image.height, v)) { const int p = image.pixels[v * image.width + u]; sum[0] += part * (p & 31); sum[1] += part * (p >> 5 & 63); sum[2] += part * (p >> 11); whole += part; }
        const int p = out.pixels[y * w + x], got[] = {p & 31, p >> 5 & 63, p >> 11}; for (int c = 0; c < 3; ++c) assert(std::abs(sum[c] / whole - got[c]) < 0.6); }
    }
    return 0;
  }
  if (std::string(argv[1]) == "decode") {
    const bool good = decode_jpeg(data, 408, 308, photo);
    assert(good == !photo.pixels.empty() && photo.pixels.size() == size_t(photo.width) * photo.height);
    std::ofstream out(argv[3], std::ios::binary);
    if (good) out.write(reinterpret_cast<const char *>(photo.pixels.data()), photo.bytes());
    assert(!good || (!decode_jpeg(data, photo.width - 1, 308, photo) && photo.pixels.empty()));
    return 0;
  }
  unsigned seed = atoi(argv[3]);
  const auto next = [&seed] { return seed = seed * 1664525u + 1013904223u, seed >> 8; };
  int good = 0;
  const int count = atoi(argv[4]);
  for (int i = 0; i < count; ++i) {
    std::string bad = data;
    for (int k = next() % 6; k >= 0; --k) bad[next() % (next() % 2 ? bad.size() : std::min<size_t>(bad.size(), 700))] = char(next());
    if (next() % 4 == 0) bad.resize(next() % bad.size());
    bad.shrink_to_fit();
    good += decode_jpeg(bad, 408, 308, photo);
  }
  assert(good > 0 && good < count);
  if (argc > 5) {  // one step beyond: it must stop here
    const std::string copy = data;
    std::vector<uint8_t> lines(100);
    printf("%d\n", argv[5][0] == 'r' ? lines.data()[94 + argc] : copy.data()[copy.size() + 1]);
  }
}
'''


def scene(size, seed):
    """Shades, sharp edges and strong colors, as in a photo with writings."""
    from PIL import Image, ImageDraw
    rnd = random.Random(seed)
    image = Image.merge("RGB", [Image.linear_gradient("L").rotate(90 * k).resize(size) for k in range(3)])
    draw = ImageDraw.Draw(image)
    for _ in range(12):
        x, y = rnd.randrange(size[0]), rnd.randrange(size[1])
        draw.ellipse([x, y, x + size[0] // 5, y + size[1] // 5], fill=tuple(rnd.randrange(256) for _ in range(3)))
    draw.text((size[0] // 4, size[1] // 3), "Swiscord", fill="white")
    return image


with tempfile.TemporaryDirectory(prefix="swiscord-jpeg-") as temp:
    temp = Path(temp)
    (temp / "main.cpp").write_text(MAIN)
    build = ["g++", "-std=c++17", "-Wall", "-I" + str(ROOT / "ui/src"), str(temp / "main.cpp"), str(ROOT / "ui/src/jpeg.cpp")]
    subprocess.run(build + ["-O2", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-o", str(temp / "jpeg")], check=True)
    out = temp / "out.raw"

    def decode(data):
        (temp / "in.jpg").write_bytes(data)
        subprocess.run([str(temp / "jpeg"), "decode", str(temp / "in.jpg"), str(out)], check=True)
        raw = out.read_bytes()
        return struct.unpack(f"<{len(raw) // 2}H", raw)

    assert decode(b"") == decode(b"\xff\xd8") == decode(b"\xff\xd8\xff\xd9") == decode(b"\x89PNG\r\n") == ()
    try:
        from io import BytesIO
        from PIL import Image
    except ImportError:
        print("JPEG: Pillow is missing, only the refusals were tried")
        raise SystemExit

    def jpeg(image, **options):
        data = BytesIO()
        image.save(data, "JPEG", **options)
        return data.getvalue()

    def kind(data):
        (temp / "in.jpg").write_bytes(data)
        return subprocess.run([str(temp / "jpeg"), "kind", str(temp / "in.jpg")], check=True, capture_output=True, text=True).stdout.strip()

    # What the log says of the ones that are refused.
    small = Image.new("RGB", (120, 80), (200, 30, 30))
    (temp / "in.jpg").write_bytes(b"")
    subprocess.run([str(temp / "jpeg"), "shrink", str(temp / "in.jpg")], check=True)
    assert kind(jpeg(small)) == "SOF0 120x80 22 11 11" and kind(jpeg(small, progressive=True, subsampling=0)) == "SOF2 120x80 11 11 11"
    assert kind(jpeg(small.convert("CMYK"))).startswith("SOF0 120x80 11 11 11 11") and kind(jpeg(small.convert("L"))) == "SOF0 120x80 11"
    assert kind(b"") == "not a JPEG 0000" and kind(b"\x89PNG") == "not a JPEG 8950" and kind(b"\xff\xd8\xff\xc0\x00") == "no size"
    for size in range(2, 200, 7):
        kind(jpeg(small)[:size])

    worst = 0
    for size in ((300, 170), (1, 1), (8, 8), (17, 33), (400, 300), (101, 180), (408, 7)):
        for options in ({"subsampling": 2}, {"subsampling": 1}, {"subsampling": 0, "quality": 95}, {"subsampling": 2, "restart_marker_blocks": 5},
                        {"subsampling": 2, "optimize": True, "quality": 30}):
            for gray in (False, True):
                image = scene(size, size[0]).convert("L" if gray else "RGB")
                data = jpeg(image, **options)
                mine = decode(data)
                assert len(mine) == size[0] * size[1], (size, options)
                right = list(Image.open(BytesIO(data)).convert("RGB").getdata())
                # The dots move every color by less than a step, and not the average.
                total = 0
                for value, color in zip(mine, right):
                    here = ((value & 31) * 255 / 31, (value >> 5 & 63) * 255 / 63, (value >> 11) * 255 / 31)
                    total += sum(abs(a - b) for a, b in zip(here, color)) / 3
                average = total / len(mine)
                worst = max(worst, average)
                assert average < 5, (size, options, gray, average)
    # Only what Discord sends: not the kind that comes in several passes.
    photo = scene((300, 170), 3)
    assert decode(jpeg(photo, progressive=True)) == () == decode(jpeg(photo.convert("CMYK")))
    assert decode(jpeg(photo.resize((409, 100)))) == ()
    assert decode(jpeg(photo)[:-600]) == ()
    for seed, options in enumerate(({}, {"restart_marker_blocks": 3}, {"subsampling": 0})):
        (temp / "in.jpg").write_bytes(jpeg(photo, **options))
        subprocess.run([str(temp / "jpeg"), "break", str(temp / "in.jpg"), str(seed + 1), "1500"], check=True)
    for beyond in ("result", "file"):
        assert subprocess.run([str(temp / "jpeg"), "break", str(temp / "in.jpg"), "1", "50", beyond], capture_output=True).returncode != 0, beyond
    print(f"JPEG: colors {worst:.1f} away at most on average, damaged files refused")
