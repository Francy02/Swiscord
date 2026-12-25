#include <png.h>

#include <algorithm>
#include <cstring>
#include <pictures.hpp>

namespace Discord {

Pixels decode_png(const std::string &data) {
  Pixels result;
  png_image image{};
  image.version = PNG_IMAGE_VERSION;
  if (!png_image_begin_read_from_memory(&image, data.data(), data.size()))
    return result;
  image.format = PNG_FORMAT_RGBA;
  if (image.width == 0 || image.height == 0 || image.width > 256 ||
      image.height > 256) {
    png_image_free(&image);
    return result;
  }
  std::vector<uint8_t> all(PNG_IMAGE_SIZE(image));
  if (!png_image_finish_read(&image, nullptr, all.data(), 0, nullptr))
    return result;
  // The middle, when an old picture is not square.
  const int w = static_cast<int>(image.width);
  const int h = static_cast<int>(image.height);
  result.size = std::min(w, h);
  result.rgba.resize(static_cast<size_t>(result.size) * result.size * 4);
  const int left = (w - result.size) / 2, top = (h - result.size) / 2;
  for (int y = 0; y < result.size; ++y)
    std::memcpy(&result.rgba[static_cast<size_t>(y) * result.size * 4],
                &all[(static_cast<size_t>(top + y) * w + left) * 4],
                static_cast<size_t>(result.size) * 4);
  return result;
}

}  // namespace Discord
