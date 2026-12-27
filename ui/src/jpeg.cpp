#include "jpeg.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace Discord {
namespace {

constexpr uint8_t zigzag[64] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

int limit(int value) { return value < 0 ? 0 : value > 255 ? 255 : value; }

// Short codes, nearly all of them, are found at once: length and value.
struct Codes {
  static constexpr int quick = 9;
  bool here = false;
  uint16_t table[1 << quick];
  uint8_t values[256];
  int32_t end[18];    // after the last code this long, as if it had 16 bits
  int32_t shift[17];  // from a code this long to its value

  bool make(const uint8_t *counts, const uint8_t *items, int total) {
    here = false;
    std::memset(table, 0, sizeof(table));
    std::memset(values, 0, sizeof(values));
    std::memcpy(values, items, total);
    int code = 0, at = 0;
    for (int length = 1; length <= 16; ++length) {
      shift[length] = at - code;
      for (int i = 0; i < counts[length - 1]; ++i, ++code, ++at) {
        if (code >= 1 << length) return false;
        if (length > quick) continue;
        const int same = 1 << (quick - length);
        std::fill_n(&table[code * same], same,
                    static_cast<uint16_t>(length << 8 | values[at]));
      }
      end[length] = code << (16 - length);
      code <<= 1;
    }
    return here = true;
  }
};

// One step of the inverse transform (Arai, Agui and Nakajima), on 8 columns
// together: the compiler does four at a time.
void transform(const float *in, float *out) {
  for (int i = 0; i < 8; ++i) {
    const float a = in[i] + in[32 + i], b = in[i] - in[32 + i];
    const float c = in[16 + i] + in[48 + i];
    const float d = (in[16 + i] - in[48 + i]) * 1.414213562f - c;
    const float e0 = a + c, e3 = a - c, e1 = b + d, e2 = b - d;

    const float f = in[40 + i] + in[24 + i], g = in[40 + i] - in[24 + i];
    const float h = in[8 + i] + in[56 + i], k = in[8 + i] - in[56 + i];
    const float o0 = h + f;
    const float turn = (g + k) * 1.847759065f;
    const float o1 = turn - g * 2.613125930f - o0;
    const float o2 = (h - f) * 1.414213562f - o1;
    const float o3 = turn - k * 1.082392200f - o2;

    out[i] = e0 + o0;
    out[56 + i] = e0 - o0;
    out[8 + i] = e1 + o1;
    out[48 + i] = e1 - o1;
    out[16 + i] = e2 + o2;
    out[40 + i] = e2 - o2;
    out[24 + i] = e3 + o3;
    out[32 + i] = e3 - o3;
  }
}

void turn_over(const float *in, float *out) {
  for (int y = 0; y < 8; ++y)
    for (int x = 0; x < 8; ++x) out[y * 8 + x] = in[x * 8 + y];
}

class Decoder {
 public:
  explicit Decoder(const std::string &data)
      : _at(reinterpret_cast<const uint8_t *>(data.data())),
        _end(_at + data.size()) {}

  bool run(int max_width, int max_height, Photograph &out) {
    _max_width = max_width;
    _max_height = max_height;
    if (!header()) return false;
    out.width = _width;
    out.height = _height;
    out.pixels.resize(static_cast<size_t>(_width) * _height);
    for (int row = 0, done = 0; row < _rows; ++row) {
      for (int column = 0; column < _columns; ++column, ++done) {
        if (_restart && done && done % _restart == 0 && !restart())
          return false;
        for (int c = 0; c < _count; ++c) {
          Part &part = _parts[c];
          for (int v = 0; v < part.v; ++v)
            for (int h = 0; h < part.h; ++h)
              if (!block(part, &part.lines[static_cast<size_t>(v) * 8 *
                                               part.stride +
                                           (column * part.h + h) * 8]))
                return false;
        }
      }
      paint(row * _tall, out);
    }
    return true;
  }

 private:
  struct Part {  // the brightness, or one of the two of the color
    int id = 0, h = 1, v = 1, scale = 0;
    int dc = 0, ac = 0, before = 0;
    int stride = 0;
    std::vector<uint8_t> lines;  // as many as a row of blocks has
    std::vector<uint8_t> wide;   // one line, as wide as the picture
  };

  const uint8_t *_at, *_end;
  int _max_width = 0, _max_height = 0;
  int _width = 0, _height = 0, _count = 0;
  int _wide = 8, _tall = 8, _columns = 0, _rows = 0, _restart = 0;
  Part _parts[3];
  float _scale[4][64];
  bool _scale_here[4] = {};
  Codes _dc[4], _ac[4];
  uint64_t _bits = 0;  // the next one is the highest
  int _have = 0, _missing = 0;  // missing: made up, after the end

  static int word(const uint8_t *p) { return p[0] << 8 | p[1]; }

  bool header() {
    if (_end - _at < 4 || word(_at) != 0xFFD8) return false;
    _at += 2;
    while (true) {
      while (_at < _end && *_at != 0xFF) ++_at;
      while (_at < _end && *_at == 0xFF) ++_at;
      if (_end - _at < 3) return false;
      const int marker = *_at++;
      const int size = word(_at) - 2;
      const uint8_t *data = _at + 2;
      if (size < 0 || size > _end - data) return false;
      _at = data + size;
      bool good = true;
      switch (marker) {
        case 0xDB: good = scales(data, size); break;
        case 0xC4: good = codes(data, size); break;
        case 0xC0: case 0xC1: good = frame(data, size); break;
        case 0xDD:
          good = size >= 2;
          if (good) _restart = word(data);
          break;
        // Red, green and blue as they are: nobody sends it.
        case 0xEE:
          good = size < 12 || std::memcmp(data, "Adobe", 5) || data[11];
          break;
        case 0xDA: return scan(data, size);
        default:  // the other kinds of JPEG, and what is only a note
          good = marker >= 0xE0;
      }
      if (!good) return false;
    }
  }

  bool scales(const uint8_t *p, int size) {
    // What the transform leaves out.
    static constexpr float left[8] = {1.f,          1.387039845f, 1.306562965f,
                                      1.175875602f, 1.f,          0.785694958f,
                                      0.541196100f, 0.275899379f};
    while (size > 0) {
      const int bytes = p[0] >> 4 ? 2 : 1, which = p[0] & 15;
      if (which > 3 || size < 1 + 64 * bytes) return false;
      for (int i = 0; i < 64; ++i) {
        const int at = zigzag[i];
        const int value = bytes == 2 ? word(p + 1 + i * 2) : p[1 + i];
        _scale[which][at] = value * left[at / 8] * left[at % 8] / 8;
      }
      _scale_here[which] = true;
      p += 1 + 64 * bytes;
      size -= 1 + 64 * bytes;
    }
    return true;
  }

  bool codes(const uint8_t *p, int size) {
    while (size > 0) {
      if (size < 17 || (p[0] >> 4) > 1 || (p[0] & 15) > 3) return false;
      int total = 0;
      for (int i = 1; i <= 16; ++i) total += p[i];
      if (total > 256 || size < 17 + total) return false;
      if (!(p[0] >> 4 ? _ac : _dc)[p[0] & 15].make(p + 1, p + 17, total))
        return false;
      p += 17 + total;
      size -= 17 + total;
    }
    return true;
  }

  bool frame(const uint8_t *p, int size) {
    if (_count || size < 6 || p[0] != 8) return false;
    _height = word(p + 1);
    _width = word(p + 3);
    _count = p[5];
    if ((_count != 1 && _count != 3) || size < 6 + 3 * _count || !_width ||
        !_height || _width > _max_width || _height > _max_height)
      return false;
    for (int c = 0; c < _count; ++c) {
      Part &part = _parts[c];
      part.id = p[6 + c * 3];
      part.h = p[7 + c * 3] >> 4;
      part.v = p[7 + c * 3] & 15;
      part.scale = p[8 + c * 3];
      if (_count == 1) part.h = part.v = 1;  // alone, one block at a time
      if (part.h < 1 || part.h > 2 || part.v < 1 || part.v > 2 ||
          part.h > _parts[0].h || part.v > _parts[0].v || part.scale > 3)
        return false;
    }
    _wide = _parts[0].h * 8;
    _tall = _parts[0].v * 8;
    _columns = (_width + _wide - 1) / _wide;
    _rows = (_height + _tall - 1) / _tall;
    for (int c = 0; c < _count; ++c) {
      Part &part = _parts[c];
      part.stride = _columns * part.h * 8;
      part.lines.resize(static_cast<size_t>(part.stride) * part.v * 8);
      if (part.h < _parts[0].h || part.v < _parts[0].v)
        part.wide.resize(static_cast<size_t>(_columns) * _wide);
    }
    return true;
  }

  bool scan(const uint8_t *p, int size) {
    if (!_count || size < 4 + 2 * _count || p[0] != _count) return false;
    for (int c = 0; c < _count; ++c) {
      Part &part = _parts[c];
      part.dc = p[2 + c * 2] >> 4;
      part.ac = p[2 + c * 2] & 15;
      if (p[1 + c * 2] != part.id || part.dc > 3 || part.ac > 3 ||
          !_dc[part.dc].here || !_ac[part.ac].here || !_scale_here[part.scale])
        return false;
    }
    p += 1 + 2 * _count;
    return p[0] == 0 && p[1] == 63 && p[2] == 0;
  }

  bool restart() {
    _bits = 0;
    _have = _missing = 0;
    while (_end - _at > 2 && _at[0] == 0xFF && _at[1] == 0xFF) ++_at;
    if (_end - _at < 2 || _at[0] != 0xFF || (_at[1] & 0xF8) != 0xD0)
      return false;
    _at += 2;
    for (Part &part : _parts) part.before = 0;
    return true;
  }

  void fill() {
    while (_have <= 56) {
      uint64_t next = 0;
      if (_at < _end && *_at != 0xFF) {
        next = *_at++;
      } else if (_end - _at > 1 && _at[1] == 0) {
        next = 0xFF;
        _at += 2;
      } else {
        ++_missing;
      }
      _bits |= next << (56 - _have);
      _have += 8;
    }
  }
  void skip(int count) {
    _bits <<= count;
    _have -= count;
  }
  // 16 bits at most, like every code: one fill() is enough for both.
  int symbol(const Codes &codes) {
    fill();
    const int next = static_cast<int>(_bits >> 48);
    if (const int found = codes.table[next >> (16 - Codes::quick)]) {
      skip(found >> 8);
      return found & 255;
    }
    for (int length = Codes::quick + 1; length <= 16; ++length)
      if (next < codes.end[length]) {
        skip(length);
        return codes.values[((next >> (16 - length)) + codes.shift[length]) &
                            255];
      }
    return -1;
  }
  int number(int size) {
    if (!size) return 0;
    const int value = static_cast<int>(_bits >> (64 - size));
    skip(size);
    return value < 1 << (size - 1) ? value - (1 << size) + 1 : value;
  }

  bool block(Part &part, uint8_t *out) {
    const float *scale = _scale[part.scale];
    float in[64] = {};
    int size = symbol(_dc[part.dc]);
    if (size < 0 || size > 15) return false;
    part.before += number(size);
    in[0] = part.before * scale[0];
    bool flat = true;
    for (int k = 1; k < 64; ++k) {
      const int next = symbol(_ac[part.ac]);
      if (next < 0) return false;
      size = next & 15;
      if (!size) {
        if (next != 0xF0) break;
        k += 15;
        continue;
      }
      k += next >> 4;
      if (k > 63) return false;
      in[zigzag[k]] = number(size) * scale[zigzag[k]];
      flat = false;
    }
    if (_missing * 8 > _have) return false;  // it ended before

    if (flat) {
      const int value = level(in[0]);
      for (int y = 0; y < 8; ++y) std::memset(out + y * part.stride, value, 8);
      return true;
    }
    float half[64], turned[64];
    transform(in, half);
    turn_over(half, turned);
    transform(turned, half);
    for (int y = 0; y < 8; ++y)
      for (int x = 0; x < 8; ++x)
        out[y * part.stride + x] = level(half[x * 8 + y]);
    return true;
  }
  static uint8_t level(float value) {
    return static_cast<uint8_t>(
        std::min(255.f, std::max(0.f, value + 128.5f)));
  }

  // The color has half of the points: those in between are a mix, so that the
  // edges are not made of steps.
  const uint8_t *color(Part &part, int y) {
    const int v = _parts[0].v / part.v;
    const int at = y / v, lines = part.v * 8;
    const uint8_t *in = &part.lines[static_cast<size_t>(at) * part.stride];
    if (part.wide.empty() && v == 1) return in;
    const int next =
        v == 1 ? at : std::clamp(y % 2 ? at + 1 : at - 1, 0, lines - 1);
    const uint8_t *beside = &part.lines[static_cast<size_t>(next) * part.stride];
    const int last = part.stride - 1;
    int before, here = in[0] * 3 + beside[0], after = here;
    for (int x = 0; x <= last; ++x) {
      before = x ? here : after;
      here = after;
      if (x < last) after = in[x + 1] * 3 + beside[x + 1];
      if (_parts[0].h == part.h) {
        part.wide[x] = static_cast<uint8_t>((here + 2) >> 2);
        continue;
      }
      part.wide[x * 2] = static_cast<uint8_t>((here * 3 + before + 8) >> 4);
      part.wide[x * 2 + 1] = static_cast<uint8_t>((here * 3 + after + 7) >> 4);
    }
    return part.wide.data();
  }

  // The shades that 16 bits do not have are made with dots.
  void paint(int top, Photograph &out) {
    static constexpr uint8_t dots[4][4] = {
        {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    const bool colors = _count == 3;
    const uint8_t *blue = nullptr, *red = nullptr;
    for (int y = 0; y < _tall && top + y < _height; ++y) {
      const uint8_t *light =
          &_parts[0].lines[static_cast<size_t>(y) * _parts[0].stride];
      if (colors) {
        blue = color(_parts[1], y);
        red = color(_parts[2], y);
      }
      uint16_t *line = &out.pixels[static_cast<size_t>(top + y) * _width];
      const uint8_t *dot = dots[(top + y) & 3];
      for (int x = 0; x < _width; ++x) {
        const int l = light[x], d = dot[x & 3];
        int r = l, g = l, b = l;
        if (colors) {
          const int cb = blue[x] - 128, cr = red[x] - 128;
          r = limit(l + ((91881 * cr + 32768) >> 16));
          g = limit(l - ((22554 * cb + 46802 * cr + 32768) >> 16));
          b = limit(l + ((116130 * cb + 32768) >> 16));
        }
        line[x] = static_cast<uint16_t>(std::min(r + d / 2, 255) >> 3 |
                                        (std::min(g + d / 4, 255) >> 2) << 5 |
                                        (std::min(b + d / 2, 255) >> 3) << 11);
      }
    }
  }
};

}  // namespace

bool decode_jpeg(const std::string &data, int max_width, int max_height,
                 Photograph &out) {
  out = {};
  if (Decoder(data).run(max_width, max_height, out)) return true;
  out = {};
  return false;
}

Photograph shrink(Photograph source, int width, int height) {
  width = std::min(width, source.width);
  height = std::min(height, source.height);
  if (width <= 0 || height <= 0 ||
      (width == source.width && height == source.height))
    return source;
  Photograph out;
  out.width = width;
  out.height = height;
  out.pixels.resize(static_cast<size_t>(width) * height);
  // Where each one begins, in 256ths of a pixel of the source.
  const auto edge = [](int at, int from, int to) {
    return static_cast<uint32_t>(static_cast<uint64_t>(at) * from * 256 / to);
  };
  for (int y = 0; y < height; ++y) {
    const uint32_t top = edge(y, source.height, height);
    const uint32_t bottom = edge(y + 1, source.height, height);
    for (int x = 0; x < width; ++x) {
      const uint32_t left = edge(x, source.width, width);
      const uint32_t right = edge(x + 1, source.width, width);
      uint64_t red = 0, green = 0, blue = 0, all = 0;
      for (uint32_t v = top / 256; v * 256 < bottom; ++v) {
        const uint32_t tall =
            std::min(bottom, (v + 1) * 256) - std::max(top, v * 256);
        const uint16_t *line = &source.pixels[size_t(v) * source.width];
        for (uint32_t h = left / 256; h * 256 < right; ++h) {
          const uint32_t part =
              tall * (std::min(right, (h + 1) * 256) - std::max(left, h * 256));
          red += uint64_t(part) * (line[h] & 31);
          green += uint64_t(part) * (line[h] >> 5 & 63);
          blue += uint64_t(part) * (line[h] >> 11);
          all += part;
        }
      }
      const auto mean = [all](uint64_t sum) {
        return static_cast<uint16_t>((sum + all / 2) / all);
      };
      out.pixels[size_t(y) * width + x] = static_cast<uint16_t>(
          mean(red) | mean(green) << 5 | mean(blue) << 11);
    }
  }
  return out;
}

std::string jpeg_kind(const std::string &data) {
  const auto at = [&](size_t i) {
    return i < data.size() ? static_cast<unsigned char>(data[i]) : 0u;
  };
  char text[64];
  if (at(0) != 0xFF || at(1) != 0xD8) {
    std::snprintf(text, sizeof(text), "not a JPEG %02x%02x", at(0), at(1));
    return text;
  }
  for (size_t i = 2; i + 4 < data.size();) {
    const unsigned mark = at(i + 1);
    if (at(i) != 0xFF || mark == 0xFF) {
      ++i;
      continue;
    }
    if (mark >= 0xC0 && mark <= 0xCF && mark != 0xC4 && mark != 0xC8 &&
        mark != 0xCC) {
      std::snprintf(text, sizeof(text), "SOF%u %ux%u", mark - 0xC0,
                    at(i + 7) << 8 | at(i + 8), at(i + 5) << 8 | at(i + 6));
      std::string kind = text;
      for (unsigned part = 0; part < at(i + 9) && part < 4; ++part) {
        std::snprintf(text, sizeof(text), " %02x", at(i + 11 + part * 3));
        kind += text;
      }
      return kind;
    }
    i += 2 + (at(i + 2) << 8 | at(i + 3));
  }
  return "no size";
}

}  // namespace Discord
