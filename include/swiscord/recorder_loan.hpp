#pragma once

#include <functional>
#include <utility>

// SysDVR takes the picture of the game from the same system recorder as Go
// Live, and each frame goes to one of the two only: both would show it broken.
// It is turned off for the time of the stream and back on afterwards, but only
// if it was on.
// No platform dependencies: tests/test_go_live.py runs it on the host.
class RecorderLoan {
 public:
  struct System {
    std::function<bool()> running, stop, start;
    std::function<void()> wait;  // about 20 ms
  };

  explicit RecorderLoan(System system) : _system(std::move(system)) {}

  // False when it is still there: the recorder cannot be used.
  bool take() {
    if (!_system.running()) return true;
    if (!_system.stop()) return false;
    for (int i = 0; i < 50; ++i) {
      if (!_system.running()) {
        _taken = true;
        return true;
      }
      _system.wait();
    }
    // It was told to leave: whatever happens, it must come back.
    _taken = true;
    return false;
  }

  bool taken() const { return _taken; }

  // Returns true when it started again.
  bool giveBack() {
    if (!_taken) return false;
    _taken = false;
    return _system.running() || _system.start();
  }

 private:
  const System _system;
  bool _taken = false;
};
