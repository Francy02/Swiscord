#pragma once

#include <cstddef>

// The heap of the module. It starts small and takes more from the system only
// when it is needed: what we do not use stays free for the other modules.
namespace ModuleMemory {
constexpr size_t step = 2 * 1024 * 1024;  // the system gives it in these pieces
constexpr size_t first = 2 * step;  // a call takes 3.3 MB, a stream more
constexpr size_t most = 6 * step;

size_t taken();  // from the system
size_t peak();   // the most that was ever in use
size_t limit();  // how far it can go: what we have, if the system has no more

// From main(): its stack is measured too.
void watch_this_stack();
// To the log, how much was needed. Only when it is more than the last time.
void report();
}  // namespace ModuleMemory
