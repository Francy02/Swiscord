#include "ultrahand_line.hpp"

#include <stb_truetype.h>

#include <swiscord/alerts.hpp>

namespace Discord {
namespace {
constexpr int font_size = 18;
constexpr int least_gap = 12;

std::string utf8(uint32_t letter) {
  if (letter < 0x80) return std::string(1, static_cast<char>(letter));
  std::string out;
  if (letter < 0x800) {
    out += static_cast<char>(0xC0 | letter >> 6);
  } else {
    out += static_cast<char>(0xE0 | letter >> 12);
    out += static_cast<char>(0x80 | (letter >> 6 & 0x3F));
  }
  return out + static_cast<char>(0x80 | (letter & 0x3F));
}

uint32_t next_letter(const std::string &text, size_t &i) {
  const auto lead = static_cast<unsigned char>(text[i++]);
  if (lead < 0xC0) return lead;
  const int extra = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : 1;
  uint32_t letter = lead & (0x3F >> extra);
  for (int k = 0; k < extra && i < text.size(); ++k, ++i)
    letter = letter << 6 | (static_cast<unsigned char>(text[i]) & 0x3F);
  return letter;
}
}  // namespace

UltrahandLine::UltrahandLine() = default;
UltrahandLine::~UltrahandLine() = default;

void UltrahandLine::addFont(const void *data, bool standard) {
  auto font = std::make_unique<stbtt_fontinfo>();
  const auto *bytes = static_cast<const unsigned char *>(data);
  const int offset = stbtt_GetFontOffsetForIndex(bytes, 0);
  if (offset < 0 || !stbtt_InitFont(font.get(), bytes, offset)) return;
  if (standard) _standard = font.get();
  _fonts.push_back(std::move(font));
}

// blank: 0 for a letter that is missing or that leaves a mark.
int UltrahandLine::advance(uint32_t letter, bool blank) const {
  const int code = static_cast<int>(letter);
  const stbtt_fontinfo *font = nullptr;
  for (const auto &entry : _fonts)
    if (const int glyph = stbtt_FindGlyphIndex(entry.get(), code)) {
      if (blank && !stbtt_IsGlyphEmpty(entry.get(), glyph)) return 0;
      font = entry.get();
      break;
    }
  if (!font) {
    if (blank || !_standard) return 0;
    font = _standard;
  }
  int units = 0, bearing = 0;
  stbtt_GetCodepointHMetrics(font, code, &units, &bearing);
  // It throws away the fractions, letter by letter.
  return static_cast<int>(units * stbtt_ScaleForPixelHeight(font, font_size));
}

int UltrahandLine::width(const std::string &text) const {
  int total = 0;
  for (size_t i = 0; i < text.size();) total += advance(next_letter(text, i));
  return total;
}

std::string UltrahandLine::spread(const std::string &title,
                                  const std::string &time, int room) const {
  if (!_standard) return "";
  const int end = room - width(time);
  std::string shown = title;
  if (width(shown) + least_gap > end) {
    std::string whole = title;
    if (whole.size() > 3 && !whole.compare(whole.size() - 3, 3, "..."))
      whole.resize(whole.size() - 3);  // already cut once
    for (size_t most = Alerts::width(whole);
         width(shown) + least_gap > end; shown = Alerts::shorten(whole, most))
      if (!most--) return "";
  }

  // Blanks of different widths, to arrive exactly at the end: how to reach
  // every distance with as few as possible.
  struct Blank {
    uint32_t letter;
    int width;
  };
  std::vector<Blank> blanks;
  for (const uint32_t letter : {0x20, 0xA0, 0x2002, 0x2003, 0x2004, 0x2005,
                                0x2006, 0x2009, 0x200A, 0x3000}) {
    const int wide = advance(letter, true);
    if (wide > 0) blanks.push_back({letter, wide});
  }
  int left = end - width(shown);
  std::vector<int> count(left + 1, -1), last(left + 1, -1);
  count[0] = 0;
  for (int at = 1; at <= left; ++at)
    for (size_t i = 0; i < blanks.size(); ++i) {
      const int before = at - blanks[i].width;
      if (before < 0 || count[before] < 0) continue;
      if (count[at] >= 0 && count[at] <= count[before] + 1) continue;
      count[at] = count[before] + 1;
      last[at] = static_cast<int>(i);
    }
  while (left > 0 && count[left] < 0) --left;
  if (left == 0) return "";
  for (; left > 0; left -= blanks[last[left]].width)
    shown += utf8(blanks[last[left]].letter);
  return shown + time;
}

int UltrahandLine::room(const std::string &config) {
  constexpr int notice = 448, picture = 88, border = 21, inset = 8;
  constexpr char key[] = "\nnotifications_switch_2_style";
  bool narrow = true;  // if it is not written
  const size_t at = config.find(key);
  if (at != std::string::npos) {
    const size_t value = config.find_first_not_of(" =", at + sizeof(key) - 1);
    narrow = value == std::string::npos || config.compare(value, 5, "false");
  }
  return notice - (narrow ? 2 * inset : 0) - picture - border;
}

}  // namespace Discord
