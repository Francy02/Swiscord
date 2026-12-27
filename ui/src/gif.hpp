#pragma once

#include <string>

#include "jpeg.hpp"

namespace Discord {

// The first picture of a GIF, from the beginning of its file: those of Klipy
// come with one line in eight, then one in four, then one in two, so half of the
// bytes already give a whole picture. The missing lines are made from those
// around them. False when it is not a GIF, there is too little of it, or it is
// larger than this. No platform dependencies: tests/test_gif.py builds it on
// the host.
bool decode_gif(const std::string &data, int max_width, int max_height,
                Photograph &out);

}  // namespace Discord
