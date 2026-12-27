#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Discord {

// A photo ready for the screen: from the lowest, 5 bits of red, 6 of green and 5
// of blue. Half the memory of the usual colors.
struct Photograph {
  int width = 0, height = 0;
  std::vector<uint16_t> pixels;
  size_t bytes() const { return pixels.size() * sizeof(uint16_t); }
};

// The servers of Discord make a small JPEG of any picture, always the plain
// kind: the usual library would take 260 KB of the 540 that the panel has left,
// this takes 10. It goes straight from the file to the result, a few lines at a
// time. False when the file is of another kind, is damaged or is larger than
// this. No platform dependencies: tests/test_jpeg.py builds it on the host.
bool decode_jpeg(const std::string &data, int max_width, int max_height,
                 Photograph &out);

// Averages every pixel that is covered. Never larger than it is.
Photograph shrink(Photograph source, int width, int height);

// For the log, when it could not be opened: "SOF2 640x480 22 11 11".
std::string jpeg_kind(const std::string &data);

}  // namespace Discord
