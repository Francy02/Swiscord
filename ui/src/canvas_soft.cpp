#include "canvas_soft.hpp"

#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>

#include <algorithm>
#include <cmath>

namespace Discord {
namespace {
#include <icons.inc>

int px(float value) { return static_cast<int>(std::lround(value)); }

uint32_t next_letter(const std::string &text, size_t &i) {
  const auto lead = static_cast<unsigned char>(text[i++]);
  if (lead < 0x80) return lead;
  const int extra = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : 1;
  uint32_t letter = lead & (0x3F >> extra);
  for (int k = 0; k < extra && i < text.size(); ++k, ++i)
    letter = letter << 6 | (static_cast<unsigned char>(text[i]) & 0x3F);
  return letter;
}

uint32_t pack(uint32_t r, uint32_t g, uint32_t b) {
  return r | g << 8 | b << 16 | 0xFF000000u;
}

uint64_t mix(uint64_t hash, uint64_t value) {
  hash = (hash ^ value) * 0x9E3779B97F4A7C15u;
  return hash ^ hash >> 29;
}
uint64_t mix(uint64_t hash, const std::string &text) {
  for (const char c : text) hash = mix(hash, static_cast<unsigned char>(c));
  return mix(hash, text.size() + 256);
}
}  // namespace

CanvasSoft::CanvasSoft(int width, int height, Loader pictures,
                       PhotoLoader photos, size_t glyph_bytes)
    : _width(width),
      _height(height),
      _most_glyph_bytes(glyph_bytes),
      _load(std::move(pictures)),
      _load_photo(std::move(photos)) {}

CanvasSoft::~CanvasSoft() = default;

static void add_font(std::vector<std::unique_ptr<stbtt_fontinfo>> &fonts,
                     const void *data) {
  auto font = std::make_unique<stbtt_fontinfo>();
  const auto *bytes = static_cast<const unsigned char *>(data);
  const int offset = stbtt_GetFontOffsetForIndex(bytes, 0);
  if (offset >= 0 && stbtt_InitFont(font.get(), bytes, offset))
    fonts.push_back(std::move(font));
}

void CanvasSoft::addFont(Font font, const void *data) {
  add_font(font == Font::Bold ? _bold : _regular, data);
}

void CanvasSoft::addFallbackFont(const void *data) {
  add_font(_fallback, data);
}

CanvasSoft::Box CanvasSoft::Box::with(const Box &other) const {
  return {std::max(x0, other.x0), std::max(y0, other.y0),
          std::min(x1, other.x1), std::min(y1, other.y1)};
}

void CanvasSoft::begin(int hidden) {
  _hidden = std::clamp(hidden, 0, _width);
  _steps.clear();
  _photos.clear();
  ++_frame;
  clip(nullptr);
  if (_lines.size() > 200)
    for (auto it = _lines.begin(); it != _lines.end();)
      it = _frame + 1 - it->second.used > 20 ? _lines.erase(it) : std::next(it);
  if (_glyph_bytes > _most_glyph_bytes) {
    _lines.clear();
    _glyphs.clear();
    _glyph_bytes = 0;
  }
  if (_rounded.size() > 32)
    for (auto it = _rounded.begin(); it != _rounded.end();)
      it = _frame - it->second.used > 20 ? _rounded.erase(it) : std::next(it);
  // While it slides everything moves; standing still, only what is noted.
  const int columns = (_width + tile - 1) / tile;
  const int rows = (_height + tile - 1) / tile;
  _tiles.assign(static_cast<size_t>(columns) * rows, mix(1, _hidden));
}

void CanvasSoft::clip(const Rect *rect) {
  _clip = {_hidden, 0, _width, _height};
  if (rect)
    _clip = _clip.with(
        {px(rect->x), px(rect->y), px(rect->right()), px(rect->bottom())});
}

// content: what else, besides the step itself, decides how it looks.
void CanvasSoft::note(Step step, uint64_t content) {
  step.seen = step.shape.with(_clip);
  if (step.seen.empty()) return;
  uint64_t hash = mix(static_cast<uint64_t>(step.kind) + 7, content);
  for (const int value :
       {step.shape.x0, step.shape.y0, step.shape.x1, step.shape.y1,
        step.seen.x0, step.seen.y0, step.seen.x1, step.seen.y1, step.radius,
        step.color.r | step.color.g << 8 | step.color.b << 16,
        static_cast<int>(step.color.a)})
    hash = mix(hash, static_cast<uint32_t>(value));
  const int columns = (_width + tile - 1) / tile;
  for (int y = step.seen.y0 / tile; y <= (step.seen.y1 - 1) / tile; ++y)
    for (int x = step.seen.x0 / tile; x <= (step.seen.x1 - 1) / tile; ++x) {
      uint64_t &square = _tiles[static_cast<size_t>(y) * columns + x];
      square = mix(square, hash);
    }
  _steps.push_back(step);
}

bool CanvasSoft::finish(float radius) {
  _radius = std::clamp(px(radius), 0, std::min(_width, _height) / 2);
  return _tiles != _last;
}

void CanvasSoft::paint(uint32_t *pixels, const uint32_t *column,
                       const uint32_t *row) {
  _pixels = pixels;
  _row = row;
  _moved.resize(_width);
  for (int x = _hidden; x < _width; ++x) _moved[x] = column[x - _hidden];
  // The part of the screen on the right of the panel.
  for (int x = 0; x < _hidden; ++x) _moved[x] = column[_width - _hidden + x];
  _column = _moved.data();
  _painted = 0;

  auto shown = std::find_if(
      _shown.begin(), _shown.end(),
      [pixels](const Shown &item) { return item.pixels == pixels; });
  if (shown == _shown.end()) {
    if (_shown.size() >= 4) _shown.clear();
    shown = _shown.insert(_shown.end(), Shown{pixels, {}});
  }
  const bool all = shown->tiles.size() != _tiles.size();
  const int columns = (_width + tile - 1) / tile;
  const int rows = (_height + tile - 1) / tile;
  const auto changed = [&](int x, int y) {
    const size_t i = static_cast<size_t>(y) * columns + x;
    return all || shown->tiles[i] != _tiles[i];
  };
  // Squares side by side are one box, equal boxes one below the other too.
  std::vector<Box> open, still;
  for (int y = 0; y <= rows; ++y) {
    still.clear();
    for (int x = 0; y < rows && x < columns; ++x) {
      if (!changed(x, y)) continue;
      const int from = x;
      while (x < columns && changed(x, y)) ++x;
      Box box{from * tile, y * tile, std::min(x * tile, _width),
              std::min((y + 1) * tile, _height)};
      for (Box &above : open)
        if (above.x0 == box.x0 && above.x1 == box.x1 && above.y1 == box.y0) {
          box.y0 = above.y0;
          above.x1 = above.x0;  // goes on here
        }
      still.push_back(box);
    }
    for (const Box &box : open)
      if (!box.empty()) draw(box);
    open.swap(still);
  }
  shown->tiles = _tiles;
  _last = _tiles;
}

void CanvasSoft::draw(const Box &box) {
  _painted += static_cast<size_t>(box.x1 - box.x0) * (box.y1 - box.y0);
  // What is below a full color is not seen.
  size_t first = 0;
  for (size_t i = _steps.size(); i-- > 0;) {
    const Step &step = _steps[i];
    if (step.kind == Step::Kind::Fill && step.color.a == 255 && !step.radius &&
        step.seen.x0 <= std::max(box.x0, _hidden) && step.seen.y0 <= box.y0 &&
        step.seen.x1 >= box.x1 && step.seen.y1 >= box.y1) {
      first = i;
      break;
    }
  }
  for (size_t i = first; i < _steps.size(); ++i) {
    const Step &step = _steps[i];
    _clip = step.seen.with(box);
    if (_clip.empty()) continue;
    const Box &at = step.shape;
    switch (step.kind) {
      case Step::Kind::Fill:
        drawFill(step);
        break;
      case Step::Kind::Icon:
        mask(static_cast<const uint8_t *>(step.data), at.x0, at.y0,
             at.x1 - at.x0, at.y1 - at.y0, step.color);
        break;
      case Step::Kind::Text: {
        const Line &line = *static_cast<const Line *>(step.data);
        const int start = at.x0 - line.left, base = at.y0 - line.top;
        for (const auto &letter : line.letters) {
          const Glyph &item = *letter.first;
          const int x = start + px(letter.second) + item.x;
          if (item.mask.empty() || x >= _clip.x1 || x + item.w <= _clip.x0)
            continue;
          mask(item.mask.data(), x, base + item.y, item.w, item.h, step.color);
        }
        break;
      }
      case Step::Kind::Picture: {
        const auto *data = static_cast<const uint8_t *>(step.data);
        const int size = at.x1 - at.x0;
        for (int y = _clip.y0; y < _clip.y1; ++y) {
          const uint8_t *p =
              data + (static_cast<size_t>(y - at.y0) * size + _clip.x0 - at.x0) * 4;
          for (int x = _clip.x0; x < _clip.x1; ++x, p += 4)
            blend(x, y, {p[0], p[1], p[2]}, p[3]);
        }
        break;
      }
      case Step::Kind::Photo:
        drawPhoto(step);
        break;
    }
  }
  round(box);
}

void CanvasSoft::round(const Box &box) {
  const int r = _radius;
  for (int j = 0; j < r; ++j)
    for (int i = 0; i < r; ++i) {
      const int x = _width - 1 - i;
      if (x < _hidden || x < box.x0 || x >= box.x1) continue;
      const float dx = r - i - 0.5f, dy = r - j - 0.5f;
      const float inside =
          std::clamp(r - std::sqrt(dx * dx + dy * dy) + 0.5f, 0.f, 1.f);
      if (inside >= 1) continue;
      const auto alpha = static_cast<uint32_t>(inside * 255 + 0.5f);
      for (const int y : {j, _height - 1 - j}) {
        if (y < box.y0 || y >= box.y1) continue;
        uint32_t &pixel = _pixels[_column[x] + _row[y]];
        // The color fades too: right however the screen mixes the layers.
        const auto part = [&](int shift) {
          return ((pixel >> shift & 255) * alpha / 255) << shift;
        };
        pixel = part(0) | part(8) | part(16) | alpha << 24;
      }
    }
  for (int y = box.y0; box.x0 < _hidden && y < box.y1; ++y)
    for (int x = box.x0; x < std::min(box.x1, _hidden); ++x)
      _pixels[_column[x] + _row[y]] = 0;
}

inline void CanvasSoft::blend(int x, int y, Color color, int alpha) {
  if (alpha <= 0) return;
  uint32_t &pixel = _pixels[_column[x] + _row[y]];
  if (alpha >= 255) {
    pixel = pack(color.r, color.g, color.b);
    return;
  }
  const auto mix = [alpha](int from, int to) {
    return static_cast<uint32_t>((from * (255 - alpha) + to * alpha + 127) /
                                 255);
  };
  pixel = pack(mix(pixel & 255, color.r), mix(pixel >> 8 & 255, color.g),
               mix(pixel >> 16 & 255, color.b));
}

void CanvasSoft::span(int x0, int x1, int y, Color color) {
  x0 = std::max(x0, _clip.x0);
  x1 = std::min(x1, _clip.x1);
  if (color.a == 255) {
    const uint32_t value = pack(color.r, color.g, color.b);
    uint32_t *line = _pixels + _row[y];
    int x = x0;
    for (; x < x1 && ((x - _hidden) & 3); ++x) line[_column[x]] = value;
    // From here on they are side by side four at a time.
    for (; x + 4 <= x1; x += 4) {
      uint32_t *four = line + _column[x];
      four[0] = four[1] = four[2] = four[3] = value;
    }
    for (; x < x1; ++x) line[_column[x]] = value;
  } else {
    for (int x = x0; x < x1; ++x) blend(x, y, color, color.a);
  }
}

void CanvasSoft::fill(const Rect &rect, Color color, float radius) {
  Step step{Step::Kind::Fill, color,
            {px(rect.x), px(rect.y), px(rect.right()), px(rect.bottom())}, {}};
  if (step.shape.empty() || color.a == 0) return;
  step.radius = std::clamp(
      std::min({px(radius), (step.shape.x1 - step.shape.x0) / 2,
                (step.shape.y1 - step.shape.y0) / 2}),
      0, 4096);
  note(step, 0);
}

void CanvasSoft::drawFill(const Step &step) {
  const int left = step.shape.x0, top = step.shape.y0;
  const int right = step.shape.x1, bottom = step.shape.y1;
  const int r = step.radius;
  const Color color = step.color;
  for (int y = _clip.y0; y < _clip.y1; ++y) {
    // How far this line is inside the corner circles.
    const int from_edge = std::min(y - top, bottom - 1 - y);
    if (from_edge >= r) {
      span(left, right, y, color);
      continue;
    }
    const float dy = r - from_edge - 0.5f;
    for (int i = 0; i < r; ++i) {
      const float dx = r - i - 0.5f;
      const float inside =
          std::clamp(r - std::sqrt(dx * dx + dy * dy) + 0.5f, 0.f, 1.f);
      const int alpha = static_cast<int>(color.a * inside + 0.5f);
      const int a = left + i, b = right - 1 - i;
      if (a >= _clip.x0 && a < _clip.x1) blend(a, y, color, alpha);
      if (b >= _clip.x0 && b < _clip.x1) blend(b, y, color, alpha);
    }
    span(left + r, right - r, y, color);
  }
}

void CanvasSoft::drawPhoto(const Step &step) {
  const auto &photo = *static_cast<const Photograph *>(step.data);
  const Box &at = step.shape;
  const int r = step.radius;
  for (int y = _clip.y0; y < _clip.y1; ++y) {
    const uint16_t *in =
        &photo.pixels[static_cast<size_t>(y - at.y0) * photo.width];
    uint32_t *line = _pixels + _row[y];
    const int from_edge = std::min(y - at.y0, at.y1 - 1 - y);
    const float dy = r - from_edge - 0.5f;
    const auto color = [&](int x) {
      const uint32_t v = in[x - at.x0];
      const uint32_t red = v & 31, green = v >> 5 & 63, blue = v >> 11;
      return Color{static_cast<uint8_t>(red << 3 | red >> 2),
                   static_cast<uint8_t>(green << 2 | green >> 4),
                   static_cast<uint8_t>(blue << 3 | blue >> 2)};
    };
    const auto corner = [&](int from, int to) {
      for (int x = from; x < to; ++x) {
        const float dx = r - std::min(x - at.x0, at.x1 - 1 - x) - 0.5f;
        const float inside =
            std::clamp(r - std::sqrt(dx * dx + dy * dy) + 0.5f, 0.f, 1.f);
        blend(x, y, color(x), static_cast<int>(255 * inside + 0.5f));
      }
    };
    // Nearly all of it is far from the corners.
    const int round = from_edge < r ? r : 0;
    const int first = std::clamp(at.x0 + round, _clip.x0, _clip.x1);
    const int last = std::clamp(at.x1 - round, first, _clip.x1);
    corner(_clip.x0, first);
    for (int x = first; x < last; ++x) {
      const Color c = color(x);
      line[_column[x]] = pack(c.r, c.g, c.b);
    }
    corner(last, _clip.x1);
  }
}

void CanvasSoft::mask(const uint8_t *data, int x, int y, int w, int h,
                      Color color) {
  const int x0 = std::max(x, _clip.x0), x1 = std::min(x + w, _clip.x1);
  const int y0 = std::max(y, _clip.y0), y1 = std::min(y + h, _clip.y1);
  for (int py = y0; py < y1; ++py) {
    const uint8_t *line = data + static_cast<size_t>(py - y) * w - x;
    for (int cx = x0; cx < x1; ++cx)
      blend(cx, py, color, color.a == 255 ? line[cx] : line[cx] * color.a / 255);
  }
}

// ---------------------------------------------------------------- text

const stbtt_fontinfo *CanvasSoft::fontFor(uint32_t letter, Font font) const {
  for (const auto *fonts : {font == Font::Bold ? &_bold : &_regular, &_fallback})
    for (const auto &entry : *fonts)
      if (stbtt_FindGlyphIndex(entry.get(), static_cast<int>(letter)))
        return entry.get();
  return nullptr;
}

const CanvasSoft::Glyph &CanvasSoft::glyph(const stbtt_fontinfo *font, int size,
                                           uint32_t letter) {
  const auto key = std::make_tuple(font, size, letter);
  const auto known = _glyphs.find(key);
  if (known != _glyphs.end()) return known->second;
  Glyph result;
  const float scale = stbtt_ScaleForMappingEmToPixels(font, size);
  const int code = static_cast<int>(letter);
  int advance, bearing;
  stbtt_GetCodepointHMetrics(font, code, &advance, &bearing);
  result.advance = advance * scale;
  int x1, y1;
  stbtt_GetCodepointBitmapBox(font, code, scale, scale, &result.x, &result.y,
                              &x1, &y1);
  result.w = x1 - result.x;
  result.h = y1 - result.y;
  if (result.w > 0 && result.h > 0) {
    result.mask.resize(static_cast<size_t>(result.w) * result.h);
    stbtt_MakeCodepointBitmap(font, result.mask.data(), result.w, result.h,
                              result.w, scale, scale, code);
  }
  _glyph_bytes += result.mask.size() + 96;
  return _glyphs.emplace(key, std::move(result)).first->second;
}

const CanvasSoft::Line &CanvasSoft::layout(const std::string &text, int size,
                                           Font font) {
  Line &line = _lines[std::make_tuple(size, font, text)];
  const bool known = line.used != 0;
  line.used = _frame + 1;  // never 0
  if (known) return line;
  float x = 0;
  const stbtt_fontinfo *before = nullptr;
  uint32_t last = 0;
  for (size_t i = 0; i < text.size();) {
    const uint32_t letter = next_letter(text, i);
    if (letter < 0x20) continue;
    const stbtt_fontinfo *found = fontFor(letter, font);
    if (!found) continue;  // an emoji: better nothing than a box
    if (before == found)
      x += stbtt_GetCodepointKernAdvance(found, static_cast<int>(last),
                                         static_cast<int>(letter)) *
           stbtt_ScaleForMappingEmToPixels(found, size);
    const Glyph &item = glyph(found, size, letter);
    line.letters.emplace_back(&item, x);
    if (!item.mask.empty()) {
      const int at = px(x) + item.x;
      const bool one = line.right > line.left;
      line.left = one ? std::min(line.left, at) : at;
      line.top = one ? std::min(line.top, item.y) : item.y;
      line.right = one ? std::max(line.right, at + item.w) : at + item.w;
      line.bottom = one ? std::max(line.bottom, item.y + item.h) : item.y + item.h;
    }
    x += item.advance;
    before = found;
    last = letter;
  }
  line.width = x;
  line.hash = mix(mix(static_cast<uint64_t>(size) * 2 + (font == Font::Bold), 3),
                  text);
  return line;
}

float CanvasSoft::measure(const std::string &text, int size, Font font) {
  return layout(text, size, font).width;
}

void CanvasSoft::text(float x, float y, const std::string &text, int size,
                      Color color, Font font) {
  const auto &fonts = font == Font::Bold ? _bold : _regular;
  if (fonts.empty() || y > _clip.y1 || y + size * 2 < _clip.y0) return;
  int ascent, descent, gap;
  stbtt_GetFontVMetrics(fonts[0].get(), &ascent, &descent, &gap);
  const int base = px(y) + static_cast<int>(std::ceil(
                               ascent * stbtt_ScaleForMappingEmToPixels(
                                            fonts[0].get(), size)));
  const int start = px(x);
  const Line &line = layout(text, size, font);
  Step step{Step::Kind::Text, color,
            {start + line.left, base + line.top, start + line.right,
             base + line.bottom},
            {}};
  step.data = &line;
  note(step, line.hash);
}

// ---------------------------------------------------------------- pictures

void CanvasSoft::icon(Icon icon, const Rect &rect, Color color) {
  const int size = px(rect.w);
  if (size <= 0) return;
  auto &small = _icons[{static_cast<int>(icon), size}];
  if (small.empty()) {
    Pixels image;
    image.size = icon_pixels;
    image.rgba.assign(static_cast<size_t>(icon_pixels) * icon_pixels * 4, 255);
    const uint8_t *alpha = icon_masks[static_cast<int>(icon)];
    for (int i = 0; i < icon_pixels * icon_pixels; ++i)
      image.rgba[i * 4 + 3] = alpha[i];
    image = resize(image, size);
    small.resize(static_cast<size_t>(size) * size);
    for (size_t i = 0; i < small.size(); ++i) small[i] = image.rgba[i * 4 + 3];
  }
  const int x = px(rect.x), y = px(rect.y);
  Step step{Step::Kind::Icon, color, {x, y, x + size, y + size}, {}};
  step.data = small.data();
  note(step, static_cast<uint64_t>(icon));
}

bool CanvasSoft::picture(const Picture &picture, const Rect &rect,
                         float radius) {
  const int size = px(rect.w), corner = px(radius);
  const auto key = std::make_tuple(
      std::to_string(picture.id) + "/" + picture.hash, size, corner);
  auto it = _rounded.find(key);
  if (it == _rounded.end()) {
    const auto pixels = _load ? _load(picture) : nullptr;
    if (!pixels) return false;
    Rounded entry;
    entry.image = resize(*pixels, size);
    if (entry.image.rgba.empty()) return false;
    round_corners(entry.image, static_cast<float>(corner));
    it = _rounded.emplace(key, std::move(entry)).first;
  }
  it->second.used = _frame;
  const int x = px(rect.x), y = px(rect.y);
  Step step{Step::Kind::Picture, {}, {x, y, x + size, y + size}, {}};
  step.radius = corner;
  step.data = it->second.image.rgba.data();
  note(step, mix(5, std::get<0>(key)));
  return true;
}

bool CanvasSoft::photo(const Photo &photo, float x, float y, float radius) {
  const auto image = _load_photo ? _load_photo(photo) : nullptr;
  if (!image || image->pixels.empty()) return false;
  // Discord may round the size in another way: in the middle of its place.
  const int w = std::min(image->width, photo.width);
  const int h = std::min(image->height, photo.height);
  const int left = px(x) + (photo.width - w) / 2;
  const int top = px(y) + (photo.height - h) / 2;
  Step step{Step::Kind::Photo, {}, {left, top, left + w, top + h}, {}};
  step.radius = std::clamp(px(radius), 0, std::min(w, h) / 2);
  step.data = image.get();
  note(step, mix(mix(mix(11, static_cast<uint64_t>(photo.message)),
                     static_cast<uint64_t>(photo.index)),
                 static_cast<uint64_t>(photo.width) << 16 | photo.height));
  _photos.push_back(image);
  return true;
}

}  // namespace Discord
