#!/usr/bin/env python3
"""The time on the right of a notice, measured as Ultrahand draws it.

Run with: python3 tests/test_notice_line.py
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]

source = r'''
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>
#include <swiscord/alerts.hpp>
#include "ultrahand_line.hpp"
using Discord::UltrahandLine;

int main(int, char **args) {
  std::ifstream file(args[1], std::ios::binary);
  const std::string data{std::istreambuf_iterator<char>(file), {}};
  assert(UltrahandLine().spread("Marco", "16:42", 323).empty());  // no fonts

  UltrahandLine line;
  line.addFont(data.data(), true);
  // What Ultrahand does with a line, written again on purpose.
  stbtt_fontinfo font;
  assert(stbtt_InitFont(&font, reinterpret_cast<const unsigned char *>(data.data()), 0));
  const float scale = stbtt_ScaleForPixelHeight(&font, 18);
  int expected = 0;
  for (const char c : std::string("Marco in #generale 16:42")) {
    int advance, bearing;
    stbtt_GetCodepointHMetrics(&font, c, &advance, &bearing);
    expected += static_cast<int>(advance * scale);
  }
  assert(line.width("Marco in #generale 16:42") == expected);

  int cut = 0;
  const std::string names[] = {"Al", "Marco", "Perché no?", "Привет", "日本語の名前", "\U0001F600 Lu", "Una persona con un nome molto lungo davvero", "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW"};
  const std::string places[] = {"", "#g", "#generale", "#un-canale-con-un-nome-lunghissimo-davvero"};
  for (const auto &who : names) for (const auto &where : places)
    for (const std::string time : {"16:42", "00:00", "9:11"}) for (const int room : {323, 339}) {
      const std::string title = Alerts::title(who, where), all = line.spread(title, time, room);
      // It ends exactly where Ultrahand puts its own time.
      assert(line.width(all) == room && all.compare(all.size() - time.size(), time.size(), time) == 0);
      const bool whole = all.compare(0, title.size(), title) == 0;
      cut += !whole;
      assert(whole || all.find("...") != std::string::npos);
      assert(all.find("....") == std::string::npos);
    }
  assert(cut > 0 && line.spread("Marco in #generale", "16:42", 323).compare(0, 18, "Marco in #generale") == 0);
  assert(line.spread("Marco", "16:42", 40).empty());  // there is no room at all

  assert(UltrahandLine::room("") == 323 && UltrahandLine::room("[ultrahand]\nnotifications=true\n") == 323);
  assert(UltrahandLine::room("[ultrahand]\nnotifications_switch_2_style=true\n") == 323);
  assert(UltrahandLine::room("[ultrahand]\nnotifications_switch_2_style=false\r\n") == 339);
  assert(UltrahandLine::room("[ultrahand]\nnotifications_switch_2_style = false\n") == 339);
  puts("Time of the notices: tests passed");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-line-") as temp:
    cpp, binary = Path(temp) / "line.cpp", Path(temp) / "line"
    cpp.write_text(source, encoding="utf-8")
    subprocess.run([
        "g++", "-std=c++17", "-O1", "-Wall", "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
        "-I" + str(ROOT / "include"), "-I" + str(ROOT / "ui/src"), "-isystem" + str(ROOT / "third_party/stb"),
        "-I" + str(ROOT / "third_party/sleepy-discord/include"),
        str(cpp), str(ROOT / "ui/src/ultrahand_line.cpp"), str(ROOT / "common/src/ipc_structures.cpp"),
        str(ROOT / "common/src/language.cpp"), "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary), str(ROOT / "ui/assets/Inter-500.ttf")], check=True)
