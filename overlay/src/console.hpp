#pragma once

#include <switch.h>

#include <string>

// What a program shown over a game needs from the console.
namespace Console {

// The loader gives us 6 MB and most of them are already taken by the panel and
// by the picture on screen. While we are open we ask the console for some more,
// and __appExit gives it back. Returns how much there is in all, 0 = unknown:
// a console that has none to spare says no, and we do with less.
size_t more_memory(size_t bytes);

// Buttons written as "ZL+ZR+DUP" after key_combo= in a section of a settings
// file. 0 when there are none, or one has a name we do not know.
u64 read_combo(const char *path, const std::string &section);
u64 parse_combo(const std::string &text);

}  // namespace Console
