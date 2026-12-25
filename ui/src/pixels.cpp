#include "pixels.hpp"

#include <algorithm>
#include <cmath>

namespace Discord {

Pixels resize(const Pixels &source, int size) {
  Pixels out;
  if (source.size <= 0 || size <= 0) return out;
  out.size = size;
  out.rgba.resize(static_cast<size_t>(size) * size * 4);
  const float scale = static_cast<float>(source.size) / size;
  for (int y = 0; y < size; ++y) {
    const float y0 = y * scale, y1 = std::max(y0 + scale, y0 + 0.01f);
    for (int x = 0; x < size; ++x) {
      const float x0 = x * scale, x1 = std::max(x0 + scale, x0 + 0.01f);
      float sum[4] = {}, total = 0;
      for (int sy = static_cast<int>(y0); sy < y1 && sy < source.size; ++sy) {
        const float wy = std::min<float>(sy + 1, y1) - std::max<float>(sy, y0);
        for (int sx = static_cast<int>(x0); sx < x1 && sx < source.size; ++sx) {
          const float w =
              wy * (std::min<float>(sx + 1, x1) - std::max<float>(sx, x0));
          const uint8_t *p =
              &source.rgba[(static_cast<size_t>(sy) * source.size + sx) * 4];
          const float a = w * p[3];
          for (int c = 0; c < 3; ++c) sum[c] += a * p[c];
          sum[3] += a;
          total += w;
        }
      }
      uint8_t *p = &out.rgba[(static_cast<size_t>(y) * size + x) * 4];
      for (int c = 0; c < 3; ++c)
        p[c] = sum[3] > 0 ? static_cast<uint8_t>(
                                std::min(255.f, sum[c] / sum[3] + 0.5f))
                          : 0;
      p[3] = total > 0
                 ? static_cast<uint8_t>(std::min(255.f, sum[3] / total + 0.5f))
                 : 0;
    }
  }
  return out;
}

void round_corners(Pixels &image, float radius) {
  const float size = image.size;
  radius = std::min(radius, size / 2);
  for (int y = 0; y < image.size; ++y)
    for (int x = 0; x < image.size; ++x) {
      const float px = x + 0.5f, py = y + 0.5f;
      const float dx = std::max({radius - px, px - (size - radius), 0.f});
      const float dy = std::max({radius - py, py - (size - radius), 0.f});
      const float inside =
          std::clamp(radius - std::sqrt(dx * dx + dy * dy) + 0.5f, 0.f, 1.f);
      uint8_t &alpha =
          image.rgba[(static_cast<size_t>(y) * image.size + x) * 4 + 3];
      alpha = static_cast<uint8_t>(alpha * inside + 0.5f);
    }
}

void stamp(Pixels &image, const Pixels &mark, float space) {
  const int from = image.size - mark.size;
  if (from < 0) return;
  const int reach = static_cast<int>(std::ceil(space));
  const auto at = [&mark](int x, int y) {
    return &mark.rgba[(static_cast<size_t>(y) * mark.size + x) * 4];
  };
  const auto solid = [&](int x, int y) {
    return x < 0 || y < 0 || x >= mark.size || y >= mark.size
               ? 0.f
               : at(x, y)[3] / 255.f;
  };
  for (int y = std::max(0, from - reach); y < image.size; ++y)
    for (int x = std::max(0, from - reach); x < image.size; ++x) {
      const int mx = x - from, my = y - from;
      float near = 0;  // how much the empty space covers this pixel
      for (int dy = -reach; dy <= reach; ++dy)
        for (int dx = -reach; dx <= reach; ++dx) {
          const float far = std::sqrt(static_cast<float>(dx * dx + dy * dy));
          near = std::max(near, solid(mx + dx, my + dy) *
                                    std::clamp(space + 1 - far, 0.f, 1.f));
        }
      uint8_t *p = &image.rgba[(static_cast<size_t>(y) * image.size + x) * 4];
      const float over = solid(mx, my);
      const float under = p[3] / 255.f * (1 - near) * (1 - over);
      const float total = over + under;
      for (int c = 0; c < 3 && total > 0; ++c)
        p[c] = static_cast<uint8_t>(
            ((over > 0 ? at(mx, my)[c] * over : 0) + p[c] * under) / total +
            0.5f);
      p[3] = static_cast<uint8_t>(total * 255 + 0.5f);
    }
}

Pixels on_disc(const Pixels &image, int size, uint8_t r, uint8_t g, uint8_t b) {
  Pixels out;
  out.size = size;
  for (int i = 0; i < size * size; ++i)
    out.rgba.insert(out.rgba.end(), {r, g, b, 255});
  const int from = (size - image.size) / 2;
  for (int y = 0; from >= 0 && y < image.size; ++y)
    for (int x = 0; x < image.size; ++x) {
      const uint8_t *in =
          &image.rgba[(static_cast<size_t>(y) * image.size + x) * 4];
      uint8_t *p = &out.rgba[(static_cast<size_t>(y + from) * size + x + from) * 4];
      for (int c = 0; c < 3; ++c)
        p[c] = static_cast<uint8_t>((in[c] * in[3] + p[c] * (255 - in[3])) / 255);
    }
  round_corners(out, size / 2.f);
  return out;
}

}  // namespace Discord
