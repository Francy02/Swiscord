#pragma once

#include <switch.h>

#include <initializer_list>

// How busy the processor of the system is, which we share with the network and
// with everything that is not the game, and how much of it is ours.
class ProcessorLoad {
 public:
  // Time spent by some threads since they started, in ticks.
  static u64 spent(std::initializer_list<const Thread *> threads) {
    u64 total = 0;
    for (const Thread *thread : threads) {
      u64 ticks = 0;
      if (thread->handle &&
          R_SUCCEEDED(svcGetInfo(&ticks, InfoType_ThreadTickCount,
                                 thread->handle, TickCountInfo_Total)))
        total += ticks;
    }
    return total;
  }

  // The same for the thread that asks.
  static u64 mine() {
    u64 ticks = 0;
    svcGetInfo(&ticks, InfoType_ThreadTickCount, CUR_THREAD_HANDLE,
               TickCountInfo_Total);
    return ticks;
  }

  // Percent since the last call. Only from a thread that stays on it.
  int busy() {
    u64 idle = 0;
    const u64 now = armGetSystemTick();
    if (R_FAILED(svcGetInfo(&idle, InfoType_IdleTickCount, INVALID_HANDLE,
                            TickCountInfo_Total)))
      return -1;
    const int result = part(now - _now - (idle - _idle), now - _now);
    _idle = idle;
    _now = now;
    return result;
  }
  static int part(u64 ticks, u64 whole) {
    return whole ? static_cast<int>(ticks * 100 / whole) : 0;
  }

 private:
  u64 _idle = 0, _now = 0;
};
