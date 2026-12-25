#pragma once

#include <switch.h>

#include <string>

// What a program shown over a game needs from the console.
namespace Console {

// The buttons go to the panel, or back to the game.
void take_buttons(bool take);

// Buttons written as "ZL+ZR+DUP" after key_combo= in a section of a settings
// file. 0 when there are none, or one has a name we do not know.
u64 read_combo(const char *path, const std::string &section);
u64 parse_combo(const std::string &text);

}  // namespace Console
