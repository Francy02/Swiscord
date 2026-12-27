#pragma once

#include <canvas.hpp>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <jpeg.hpp>
#include <map>
#include <memory>
#include <pixels.hpp>
#include <string>
#include <tuple>
#include <vector>

struct stbtt_fontinfo;

namespace Discord {

// Draws with the processor straight into the picture that goes on screen: the
// graphics chip belongs to the game, and its driver alone weighs more than the
// whole app. The calls are only noted down: then the squares of the screen that
// changed are drawn, and nothing else. The processor is the one of the stream.
// No platform dependencies: tests/test_panel.py builds it on the host.
class CanvasSoft : public Canvas {
 public:
  using Loader = std::function<std::shared_ptr<const Pixels>(const Picture &)>;
  using PhotoLoader =
      std::function<std::shared_ptr<const Photograph>(const Photo &)>;

  // glyph_bytes: the memory for letters already drawn.
  CanvasSoft(int width, int height, Loader pictures, PhotoLoader photos = {},
             size_t glyph_bytes = 160 * 1024);
  ~CanvasSoft() override;

  // The data must outlive the canvas. The first font with a letter wins.
  void addFont(Font font, const void *data);
  void addFallbackFont(const void *data);

  // Before the calls of a frame, which must cover the whole picture.
  // hidden: how many pixels of the panel are still beyond the left edge.
  void begin(int hidden = 0);
  // After them. radius, for a panel: rounds its right corners, the left ones are
  // on the edge of the screen, and leaves the game visible through them and
  // where the panel has not arrived yet.
  // Returns false when the last picture painted is already like this.
  bool finish(float radius = 0);
  // RGBA, one byte each. Pixel (x, y) is at pixels[column[x] + row[y]]: the
  // screen does not keep its lines one after the other. The memory must still
  // hold what was painted there the last time.
  void paint(uint32_t *pixels, const uint32_t *column, const uint32_t *row);
  // How many pixels the last paint() went over.
  size_t painted() const { return _painted; }

  void fill(const Rect &rect, Color color, float radius) override;
  void text(float x, float y, const std::string &text, int size, Color color,
            Font font) override;
  float measure(const std::string &text, int size, Font font) override;
  void icon(Icon icon, const Rect &rect, Color color) override;
  bool picture(const Picture &picture, const Rect &rect, float radius) override;
  bool photo(const Photo &photo, float x, float y, float radius) override;
  void clip(const Rect *rect) override;

 private:
  struct Glyph {
    int x = 0, y = 0, w = 0, h = 0;
    float advance = 0;
    std::vector<uint8_t> mask;
  };
  // A piece of text already measured.
  struct Line {
    std::vector<std::pair<const Glyph *, float>> letters;
    float width = 0;
    int left = 0, top = 0, right = 0, bottom = 0;  // from the start of the base
    uint64_t hash = 0;
    uint32_t used = 0;
  };
  struct Box {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool empty() const { return x0 >= x1 || y0 >= y1; }
    Box with(const Box &other) const;
  };
  // One call. The data belongs to the caches below, emptied only by begin().
  struct Step {
    enum class Kind : uint8_t { Fill, Text, Icon, Picture, Photo } kind;
    Color color;
    Box shape, seen;  // seen: inside the clip
    int radius = 0;
    const void *data = nullptr;
  };
  // What is in each of the pictures shown in turn.
  struct Shown {
    const uint32_t *pixels = nullptr;
    std::vector<uint64_t> tiles;
  };
  struct Rounded {
    Pixels image;
    uint32_t used = 0;
  };

  const int _width, _height;
  const size_t _most_glyph_bytes;
  Loader _load;
  PhotoLoader _load_photo;
  uint32_t *_pixels = nullptr;
  const uint32_t *_column = nullptr, *_row = nullptr;
  int _hidden = 0, _radius = 0;
  std::vector<uint32_t> _moved;  // columns while it slides
  Box _clip;
  uint32_t _frame = 0;
  size_t _painted = 0;

  static constexpr int tile = 32;
  std::vector<Step> _steps;
  std::vector<std::shared_ptr<const Photograph>> _photos;  // of the steps
  std::vector<uint64_t> _tiles, _last;
  std::vector<Shown> _shown;

  std::vector<std::unique_ptr<stbtt_fontinfo>> _regular, _bold, _fallback;
  std::map<std::tuple<const stbtt_fontinfo *, int, uint32_t>, Glyph> _glyphs;
  size_t _glyph_bytes = 0;
  std::map<std::tuple<int, Font, std::string>, Line> _lines;
  std::map<std::pair<int, int>, std::vector<uint8_t>> _icons;
  std::map<std::tuple<std::string, int, int>, Rounded> _rounded;

  const Line &layout(const std::string &text, int size, Font font);
  const stbtt_fontinfo *fontFor(uint32_t letter, Font font) const;
  const Glyph &glyph(const stbtt_fontinfo *font, int size, uint32_t letter);
  void note(Step step, uint64_t content);
  void draw(const Box &box);
  void round(const Box &box);
  void blend(int x, int y, Color color, int alpha);
  void span(int x0, int x1, int y, Color color);
  void drawFill(const Step &step);
  void drawPhoto(const Step &step);
  void mask(const uint8_t *data, int x, int y, int w, int h, Color color);
};

}  // namespace Discord
