#pragma once

#include <cstdint>
#include <vector>

// Where each pixel of a picture is in the memory read by the screen:
// 64x8 byte tiles, 16 of them in a column, then the next column. The offset is
// a sum of two parts, one for x and one for y.
struct ScreenLayout {
  std::vector<uint32_t> column, row;

  // stride in bytes, a multiple of 64; size is the bytes of one pixel.
  ScreenLayout(uint32_t width, uint32_t height, uint32_t stride,
               uint32_t size = 4) {
    for (uint32_t x = 0; x < width; ++x) {
      const uint32_t b = x * size;
      column.push_back(((b / 64) * 64 * 128 + ((b & 32) << 3) +
                        ((b & 16) << 1) + (b & 15)) /
                       size);
    }
    for (uint32_t y = 0; y < height; ++y)
      row.push_back(((y / 128) * stride * 128 + ((y & 127) / 8) * 512 +
                     ((y & 6) << 5) + ((y & 1) << 4)) /
                    size);
  }
};
