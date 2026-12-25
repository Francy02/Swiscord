#pragma once

#include <cstdint>
#include <vector>

namespace Discord {

// Square image, straight (not premultiplied) RGBA.
struct Pixels {
  int size = 0;
  std::vector<uint8_t> rgba;
};

// Averages every source pixel covered: shrinking a photo four times with
// plain texture filtering would leave jagged edges.
Pixels resize(const Pixels &source, int size);
// Transparent outside a rounded square.
void round_corners(Pixels &image, float radius);
// Puts a smaller picture in the bottom right corner, with some empty space
// around it so that it stands out.
void stamp(Pixels &image, const Pixels &mark, float space);
// The picture in the middle of a coloured disc.
Pixels on_disc(const Pixels &image, int size, uint8_t r, uint8_t g, uint8_t b);
}  // namespace Discord
