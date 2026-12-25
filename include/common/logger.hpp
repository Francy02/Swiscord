#pragma once

#include <atomic>

#ifndef LOG_PATH
#define LOG_PATH "/config/swiscord"
#endif

namespace Logger {

void write(const char *format, ...);

// Set by a thread that would only fill the log, such as picture downloads.
extern thread_local bool quiet;

// With this the lines stay in memory until flush(), or until there is no more
// room: opening a file for each one keeps everybody waiting for the card, which
// a game is reading too.
extern std::atomic<bool> later;
void flush();

}
