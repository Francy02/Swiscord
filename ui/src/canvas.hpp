#pragma once

#include <cstdint>
#include <string>

// What the interface needs to draw itself. The console implements it with SDL,
// tests/test_discord_view.py records the calls and turns them into pictures.
namespace Discord {

struct Color {
  uint8_t r = 0, g = 0, b = 0, a = 255;
};

struct Rect {
  float x = 0, y = 0, w = 0, h = 0;

  bool has(float px, float py) const {
    return px >= x && px < x + w && py >= y && py < y + h;
  }
  Rect grow(float by) const {
    return {x - by, y - by, w + 2 * by, h + 2 * by};
  }
  float right() const { return x + w; }
  float bottom() const { return y + h; }
  float cx() const { return x + w / 2; }
  float cy() const { return y + h / 2; }
};

enum class Icon {
#include "icon_names.inc"
};

enum class Font { Regular, Bold };

// A picture on Discord's servers.
struct Picture {
  enum class Kind { Server, User, Group } kind = Kind::User;
  int64_t id = 0;
  std::string hash;
};

// One of those in a message, as large as it is drawn.
struct Photo {
  int64_t message = 0;
  int index = 0;
  int width = 0, height = 0;
  // Or something else, with a number of ours:
  std::string screenshot;  // of the console
  std::string gif;         // of a search, where its small copy is
};

class Canvas {
 public:
  virtual ~Canvas() = default;

  virtual void fill(const Rect &rect, Color color, float radius = 0) = 0;
  // y is the top of the line, which is 1.25 times the size.
  virtual void text(float x, float y, const std::string &text, int size,
                    Color color, Font font = Font::Regular) = 0;
  virtual float measure(const std::string &text, int size,
                        Font font = Font::Regular) = 0;
  virtual void icon(Icon icon, const Rect &rect, Color color) = 0;
  // False while the picture is not there yet: draw something else.
  virtual bool picture(const Picture &picture, const Rect &rect,
                       float radius) = 0;
  virtual bool photo(const Photo &photo, float x, float y, float radius) = 0;
  // nullptr = the whole screen.
  virtual void clip(const Rect *rect) = 0;
};

}  // namespace Discord
