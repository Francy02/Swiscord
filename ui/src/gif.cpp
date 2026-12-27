#include "gif.hpp"

#include <algorithm>
#include <cstring>
#include <memory>

namespace Discord {
namespace {
// The file, a byte at a time. After the end there is nothing.
struct Bytes {
  const uint8_t *data;
  size_t size, at = 0;

  bool has(size_t count) const { return size - at >= count; }
  int next() { return at < size ? data[at++] : -1; }
  int word() {
    const int low = next(), high = next();
    return low < 0 || high < 0 ? -1 : low | high << 8;
  }
  // Pieces of up to 255 bytes, until an empty one.
  void skip() {
    for (int length = next(); length > 0; length = next())
      at = std::min(size, at + static_cast<size_t>(length));
  }
};

struct Colors {
  uint16_t values[256] = {};

  bool read(Bytes &file, int count) {
    if (!file.has(static_cast<size_t>(count) * 3)) return false;
    for (int i = 0; i < count; ++i) {
      const int r = file.next(), g = file.next(), b = file.next();
      values[i] = static_cast<uint16_t>(r >> 3 | g >> 2 << 5 | b >> 3 << 11);
    }
    return true;
  }
};

// Where the points go, in the order in which they come.
class Lines {
 public:
  Lines(Photograph &out, int x, int y, int width, int height, bool mixed)
      : _out(out), _x(x), _y(y), _width(width), _height(height),
        _step(mixed ? 8 : 1), _mixed(mixed) {}

  void put(uint16_t color, bool seen) {
    if (full()) return;
    const int x = _x + _column, y = _y + _line;
    if (seen && x < _out.width && y < _out.height)
      _out.pixels[static_cast<size_t>(y) * _out.width + x] = color;
    if (++_column < _width) return;
    _column = 0;
    ++_done;
    _line += _step;
    while (_mixed && _line >= _height && _pass < 3) {
      constexpr int first[] = {0, 4, 2, 1}, steps[] = {8, 8, 4, 2};
      _line = first[++_pass];
      _step = steps[_pass];
    }
  }
  bool full() const { return _done >= _height; }

  // False when too little arrived.
  bool complete() {
    if (full()) return true;
    if (!_mixed || _pass < 2) return false;
    // From the lines that are far to those that are near.
    for (const int near : {2, 1})
      for (int y = near; y < _height; y += near * 2)
        if (!arrived(y)) between(y, near);
    return true;
  }

 private:
  Photograph &_out;
  const int _x, _y, _width, _height;
  int _step, _line = 0, _column = 0, _done = 0, _pass = 0;
  const bool _mixed;

  bool arrived(int y) const {
    const int pass = y % 8 == 0 ? 0 : y % 8 == 4 ? 1 : y % 4 == 2 ? 2 : 3;
    return pass < _pass || (pass == _pass && y < _line);
  }
  void between(int y, int near) {
    const int above = _y + y - near;
    const int below = y + near < _height ? above + near * 2 : above;
    const int line = _y + y;
    if (line >= _out.height) return;
    const auto row = [this](int which) {
      return &_out.pixels[static_cast<size_t>(which) * _out.width];
    };
    const uint16_t *a = row(above), *b = row(below < _out.height ? below : above);
    uint16_t *to = row(line);
    for (int x = _x; x < std::min(_x + _width, _out.width); ++x)
      to[x] = static_cast<uint16_t>((a[x] & b[x]) + (((a[x] ^ b[x]) & 0xF7DE) >> 1));
  }
};

// Each code is another one and a point more.
struct Codes {
  uint16_t before[4096];
  uint8_t last[4096], stack[4097];
};

void read_points(Bytes &file, const Colors &colors, int clear_color,
                 Lines &lines) {
  const int start = file.next();
  if (start < 2 || start > 8) return;
  const auto codes = std::make_unique<Codes>();
  const int clear = 1 << start;
  int size = start + 1, next = clear + 2, old = -1, left = 0, count = 0;
  uint32_t bits = 0;
  uint8_t first = 0;
  while (!lines.full()) {
    while (count < size) {
      if (!left && (left = file.next()) <= 0) return;
      const int byte = file.next();
      if (byte < 0) return;
      --left;
      bits |= static_cast<uint32_t>(byte) << count;
      count += 8;
    }
    const int code = static_cast<int>(bits & ((1u << size) - 1));
    bits >>= size;
    count -= size;
    if (code == clear) {
      size = start + 1;
      next = clear + 2;
      old = -1;
      continue;
    }
    if (code == clear + 1) return;
    int top = 0, now = code;
    if (old < 0) {
      if (code > clear) return;
    } else if (code >= next) {
      if (code > next) return;  // damaged
      codes->stack[top++] = first;
      now = old;
    }
    while (now >= clear) {
      codes->stack[top++] = codes->last[now];
      now = codes->before[now];
    }
    first = static_cast<uint8_t>(now);
    codes->stack[top++] = first;
    if (old >= 0 && next < 4096) {
      codes->before[next] = static_cast<uint16_t>(old);
      codes->last[next] = first;
      if (++next == 1 << size && size < 12) ++size;
    }
    old = code;
    while (top) {
      const uint8_t point = codes->stack[--top];
      lines.put(colors.values[point], point != clear_color);
    }
  }
}
}  // namespace

bool decode_gif(const std::string &data, int max_width, int max_height,
                Photograph &out) {
  if (data.size() < 14 || data.compare(0, 4, "GIF8") != 0) return false;
  Bytes file{reinterpret_cast<const uint8_t *>(data.data()), data.size(), 6};
  const int width = file.word(), height = file.word();
  if (width < 1 || height < 1 || width > max_width || height > max_height)
    return false;
  const int flags = file.next();
  file.at += 2;
  Colors colors;
  if ((flags & 0x80) && !colors.read(file, 2 << (flags & 7))) return false;
  int clear_color = -1;
  while (true) {
    const int block = file.next();
    if (block == 0x21) {
      const bool control = file.next() == 0xF9;
      if (control && file.has(5) && file.data[file.at] == 4 &&
          (file.data[file.at + 1] & 1))
        clear_color = file.data[file.at + 4];
      file.skip();
      continue;
    }
    if (block != 0x2C || !file.has(9)) return false;
    const int x = file.word(), y = file.word(), w = file.word(),
              h = file.word(), kind = file.next();
    if (w < 1 || h < 1) return false;
    if ((kind & 0x80) && !colors.read(file, 2 << (kind & 7))) return false;
    out.width = width;
    out.height = height;
    // What the picture does not cover: the color of the window under it.
    out.pixels.assign(static_cast<size_t>(width) * height, 0x3165);
    Lines lines(out, x, y, w, h, kind & 0x40);
    read_points(file, colors, clear_color, lines);
    if (lines.complete()) return true;
    out = {};
    return false;
  }
}

}  // namespace Discord
