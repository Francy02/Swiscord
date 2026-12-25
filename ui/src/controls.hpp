#pragma once

#include <switch.h>

#include "view.hpp"

namespace Discord {

inline double seconds() { return armTicksToNs(armGetSystemTick()) / 1e9; }

// Every controller, and the touch screen.
class Pad {
 public:
  Pad() {
    padConfigureInput(8, HidNpadStyleSet_NpadStandard);
    padInitializeAny(&_pad);
    hidInitializeTouchScreen();
  }

  void scan() {
    padUpdate(&_pad);
    if (hidGetTouchScreenStates(&_touch, 1) == 0) _touch.count = 0;
  }

  u64 pressed() const { return padGetButtonsDown(&_pad); }
  u64 held() const { return padGetButtons(&_pad); }
  // Where the first finger is, or nullptr.
  const HidTouchState *finger() const {
    return _touch.count > 0 ? _touch.touches : nullptr;
  }

 private:
  PadState _pad{};
  HidTouchScreenState _touch{};
};

// Turns buttons and touch into what the interface understands. What is pressed
// between two drawings is kept until done().
class Controls {
 public:
  const Input &input() const { return _input; }

  void buttons(u64 pressed, u64 held, double now) {
    // While a combination is being pressed the directions do not move anything.
    const u64 arrows = held & (HidNpadButton_ZL | HidNpadButton_ZR) ? 0 : held;
    _input.up |= _up.update(
        arrows & (HidNpadButton_Up | HidNpadButton_StickLUp | HidNpadButton_StickRUp), now);
    _input.down |= _down.update(
        arrows & (HidNpadButton_Down | HidNpadButton_StickLDown | HidNpadButton_StickRDown), now);
    _input.left |= _left.update(
        arrows & (HidNpadButton_Left | HidNpadButton_StickLLeft | HidNpadButton_StickRLeft), now);
    _input.right |= _right.update(
        arrows & (HidNpadButton_Right | HidNpadButton_StickLRight | HidNpadButton_StickRRight), now);
    _input.a |= (pressed & HidNpadButton_A) != 0;
    _input.b |= (pressed & HidNpadButton_B) != 0;
    _input.x |= (pressed & HidNpadButton_X) != 0;
    _input.y |= (pressed & HidNpadButton_Y) != 0;
    _input.l |= (pressed & HidNpadButton_L) != 0;
    _input.r |= (pressed & HidNpadButton_R) != 0;
    _input.plus |= (pressed & HidNpadButton_Plus) != 0;
    _input.minus |= (pressed & HidNpadButton_Minus) != 0;
  }

  // finger: on the screen now, at this point of the interface.
  void touch(bool finger, float x = 0, float y = 0) {
    if (finger) {
      _input.tx = x;
      _input.ty = y;
      _tapped = true;
    }
    _input.touching = finger || _tapped;  // a quick tap is not lost
  }

  bool active() const {
    return _input.up || _input.down || _input.left || _input.right ||
           _input.a || _input.b || _input.x || _input.y || _input.l ||
           _input.r || _input.plus || _input.minus || _input.touching;
  }

  void done() {
    _input = {};
    _tapped = false;
  }

 private:
  // A held direction repeats, slowly at first.
  class Repeat {
   public:
    bool update(bool held, double now) {
      if (!held) {
        _held = false;
        return false;
      }
      if (_held && now < _next) return false;
      _next = now + (_held ? 0.08 : 0.35);
      _held = true;
      return true;
    }

   private:
    bool _held = false;
    double _next = 0;
  };

  Input _input;
  Repeat _up, _down, _left, _right;
  bool _tapped = false;
};

}  // namespace Discord
