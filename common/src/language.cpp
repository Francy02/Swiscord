#include <common/language.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#ifdef __SWITCH__
#include <switch.h>
#endif

namespace {

#include <common/language_table.inc>

const Translation *used = nullptr;
bool american = false;

}  // namespace

namespace Language {

void use(const std::string &code) {
  used = nullptr;
  american = code == "en-US";
  // The older names of the same languages, then without the country.
  std::string wanted = code == "zh-CN"   ? "zh-Hans"
                       : code == "zh-TW" ? "zh-Hant"
                                         : code;
  for (int i = 0; i < 2 && !used; ++i) {
    for (const auto &item : translations)
      if (wanted == item.code) used = &item;
    wanted = wanted.substr(0, wanted.find('-'));
  }
}

void fromConsole() {
#ifdef __SWITCH__
  if (R_FAILED(setInitialize())) return;
  u64 code = 0;
  if (R_SUCCEEDED(setGetSystemLanguage(&code))) {
    char text[sizeof(code) + 1]{};
    std::memcpy(text, &code, sizeof(code));
    use(text);
  }
  setExit();
#endif
}

const char *current() { return used ? used->code : "en"; }

const char *translate(const char *text) {
  if (!used) return text;
  const auto end = std::end(texts);
  const auto it = std::lower_bound(
      std::begin(texts), end, text,
      [](const char *a, const char *b) { return std::strcmp(a, b) < 0; });
  return it != end && !std::strcmp(*it, text) ? used->texts[it - texts] : text;
}

std::string fill(const char *text, std::initializer_list<std::string> values) {
  std::string out;
  for (; *text; ++text) {
    const size_t index = text[0] == '%' ? text[1] - '1' : values.size();
    if (index < values.size()) {
      out += values.begin()[index];
      ++text;
    } else {
      out += *text;
    }
  }
  return out;
}

bool hours24() { return !american; }

std::string clock(int hour, int minute) {
  char text[16];
  if (american)
    std::snprintf(text, sizeof(text), "%d:%02d %s", (hour + 11) % 12 + 1,
                  minute % 60, hour % 24 < 12 ? "AM" : "PM");
  else
    std::snprintf(text, sizeof(text), "%02d:%02d", hour % 24, minute % 60);
  return text;
}

std::string date(int day, int month, int year) {
  const std::string names =
      tr("January|February|March|April|May|June|July|August|September|October|"
         "November|December");
  size_t from = 0;
  for (int i = 1; i < month && from < names.size(); ++i)
    from = std::min(names.find('|', from), names.size() - 1) + 1;
  const std::string name = names.substr(from, names.find('|', from) - from);
  return fill(american ? "%2 %1, %3" : tr("%1 %2 %3"),
              {std::to_string(day), name, std::to_string(year)});
}

}  // namespace Language
