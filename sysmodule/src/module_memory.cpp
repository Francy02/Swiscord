#include "module_memory.hpp"

#include <switch.h>
#include <sys/reent.h>

#include <atomic>
#include <cerrno>
#include <common/logger.hpp>
#include <cstdint>

namespace {
char *base;
std::atomic<size_t> used{0}, highest{0}, mapped{0};
std::atomic<bool> refused{false};

const uint64_t *stack;
size_t stack_size;

// The system gives the stack full of zeros, and it is used from the top: where
// they end is the furthest it ever went.
size_t stack_used() {
  const size_t words = stack_size / sizeof(uint64_t);
  size_t free = 0;
  while (free < words && !stack[free]) ++free;
  return stack_size - free * sizeof(uint64_t);
}

unsigned long long system_free() {
  u64 total = 0, busy = 0;
  if (R_FAILED(svcGetSystemInfo(&total, SystemInfoType_TotalPhysicalMemorySize,
                                INVALID_HANDLE, PhysicalMemorySystemInfo_System)) ||
      R_FAILED(svcGetSystemInfo(&busy, SystemInfoType_UsedPhysicalMemorySize,
                                INVALID_HANDLE, PhysicalMemorySystemInfo_System)))
    return 0;
  return total - busy;
}
}  // namespace

extern "C" {
void __libnx_initheap(void) {
  void *address = nullptr;
  // Without memory we leave in silence: the console goes on without us.
  if (R_FAILED(svcSetHeapSize(&address, ModuleMemory::first))) svcExitProcess();
  base = static_cast<char *>(address);
  mapped = ModuleMemory::first;
}

// Where malloc() takes its memory from. It holds its own lock when it calls, so
// nothing here may ask for memory or write to the log.
void *_sbrk_r(struct _reent *state, ptrdiff_t change) {
  const size_t before = used, after = before + change;
  if (change > 0 && after > mapped) {
    const size_t wanted =
        (after + ModuleMemory::step - 1) / ModuleMemory::step * ModuleMemory::step;
    void *address = nullptr;
    if (after > ModuleMemory::most ||
        (refused = R_FAILED(svcSetHeapSize(&address, wanted)))) {
      state->_errno = ENOMEM;
      return reinterpret_cast<void *>(-1);
    }
    mapped = wanted;
  }
  used = after;
  if (after > highest) highest = after;
  return base + before;
}
}

size_t ModuleMemory::taken() { return mapped; }
size_t ModuleMemory::peak() { return highest; }
size_t ModuleMemory::limit() { return refused ? mapped.load() : most; }

void ModuleMemory::watch_this_stack() {
  MemoryInfo info{};
  u32 page = 0;
  if (R_FAILED(svcQueryMemory(&info, &page, reinterpret_cast<u64>(&info)))) return;
  stack = reinterpret_cast<const uint64_t *>(info.addr);
  stack_size = info.size;
}

void ModuleMemory::report() {
  static size_t heap_told = 0, stack_told = 0;
  const size_t heap_now = peak(), stack_now = stack_used();
  if (heap_now < heap_told + 256 * 1024 && stack_now < stack_told + 16 * 1024)
    return;
  heap_told = heap_now;
  stack_told = stack_now;
  Logger::write(
      "Memory: at most %zu KB in use, %zu KB taken; stack %zu of %zu KB; "
      "%llu KB free in the system\n",
      heap_now / 1024, taken() / 1024, stack_now / 1024, stack_size / 1024,
      system_free() / 1024);
}
