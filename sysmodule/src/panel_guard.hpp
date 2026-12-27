#pragma once

#include <switch.h>

#include <functional>
#include <utility>

// The panel keeps the buttons away from the game while it is open. If it stops
// all of a sudden the game would never hear them again, and with the panel goes
// the program that opens it: nothing would answer until the console restarts.
// We see its connection close, and put both things right.
class PanelGuard {
 public:
  struct Console {
    std::function<void()> give_buttons;
    std::function<bool()> loader_runs;  // Ultrahand's, where the panel lives
    std::function<void()> start_loader;
    std::function<u64()> milliseconds;
  };

  explicit PanelGuard(Console console) : _console(std::move(console)) {}

  // The panel says when it takes the buttons and when it gave them back.
  void hold(Handle session, bool held) { _panel = held ? session : 0; }

  // A program closed its connection.
  void gone(Handle session) {
    if (!_panel || session != _panel) return;
    _panel = 0;
    _console.give_buttons();
    _next = _console.milliseconds();
    _until = _next + 15000;  // the console writes its report first
  }

  // Now and then. If the loader is still there it does not need us.
  void step() {
    if (!_until) return;
    const u64 now = _console.milliseconds();
    if (now < _next) return;
    _next = now + 500;
    if (!_console.loader_runs()) {
      _until = 0;
      _console.start_loader();
    } else if (now >= _until) {
      _until = 0;
    }
  }

 private:
  const Console _console;
  Handle _panel = 0;
  u64 _next = 0, _until = 0;
};
