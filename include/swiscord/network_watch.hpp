#pragma once

#include <cstdint>
#include <ctime>

// Tells when the console is back online, so that nobody waits for a timer. It is
// only a hint: consoles that block Nintendo's servers may never look connected.
class NetworkWatch {
 public:
  enum class Event { None, Lost, Back };

  NetworkWatch();
  ~NetworkWatch();
  NetworkWatch(const NetworkWatch &) = delete;
  NetworkWatch &operator=(const NetworkWatch &) = delete;

  Event poll();
  bool online() const { return _online; }  // at the last poll()

  // Milliseconds of a clock that also runs in standby (one second resolution).
  static int64_t clock();

 private:
  bool _available = false;
  bool _known = false;
  bool _online = false;
  int _offline_polls = 0;
  time_t _polled = 0;
};
