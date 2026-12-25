#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct stbtt_fontinfo;

namespace Discord {

// The first line of an Ultrahand notice. Ultrahand can put the time on the
// right only as "4:42 PM": to have ours there, the room between the title and
// the time is made of blanks, measured as Ultrahand does.
class UltrahandLine {
 public:
  UltrahandLine();
  ~UltrahandLine();

  // The fonts of the console, in the order in which Ultrahand looks for a
  // letter. standard: the one for the letters that nobody has. The data must
  // stay there.
  void addFont(const void *data, bool standard = false);

  // How far the pen moves, in pixels.
  int width(const std::string &text) const;
  // The time ends where the room ends; a title that is too long is cut. Empty
  // when it cannot be done.
  std::string spread(const std::string &title, const std::string &time,
                     int room) const;

  // From the content of Ultrahand's config.ini: with the style of the Switch 2
  // notices are narrower.
  static int room(const std::string &config);

 private:
  std::vector<std::unique_ptr<stbtt_fontinfo>> _fonts;
  const stbtt_fontinfo *_standard = nullptr;

  int advance(uint32_t letter, bool blank = false) const;
};

}  // namespace Discord
