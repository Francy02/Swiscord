#pragma once

#include <initializer_list>
#include <string>

// The texts of Swiscord in the language of the console. In the code they are
// written in English; the translations are in languages/, one file each, and
// tools/languages.py puts them together.
namespace Language {

// "it", "en-US", "zh-Hans"... What is not known is English.
void use(const std::string &code);
void fromConsole();
const char *current();

// "%1 in %2": the order may change from a language to another.
std::string fill(const char *text, std::initializer_list<std::string> values);

// 16:42, or 4:42 PM.
bool hours24();
std::string clock(int hour, int minute);
// 24 December 2026. month: from 1.
std::string date(int day, int month, int year);

const char *translate(const char *text);

}  // namespace Language

// The text must be written between the brackets: the tool looks for it there.
inline const char *tr(const char *text) { return Language::translate(text); }
