#pragma once

#include <cstdint>

// What the user asked for, kept while the network is down. It only decides when
// to try again: it never opens or closes anything. Times are milliseconds of a
// clock that also runs while the console sleeps.
class VoiceRecovery {
 public:
  // Longer than this and nobody expects to be live again: rejoining by itself
  // hours later would broadcast the game and the microphone by surprise.
  static constexpr int64_t kMaxOutage = 10 * 60 * 1000;
  static constexpr int64_t kStable = 60 * 1000;
  static constexpr int kVoiceAttempts = 8;
  static constexpr int kLiveAttempts = 4;

  // 4014 also follows a dropped Gateway session or a moved voice server: the
  // client tells these apart from a kick.
  static bool retryable(int code) {
    switch (code) {
      case -2:    // local encryption failure
      case 4004:  // authentication failed
      case 4012:  // unknown protocol
      case 4016:  // unknown encryption mode
      case 4017:  // DAVE required
      case 4021:  // rate limited: Discord asks not to reconnect
      case 4022:  // call terminated
        return false;
      default:
        return true;
    }
  }

  void clear() {
    const int64_t tick = _last_tick;
    *this = VoiceRecovery();
    _last_tick = tick;
  }

  void userJoined() {
    clear();
    _wanted = true;
  }

  void userLive(bool enabled) {
    _live_wanted = enabled;
    _live_ok = false;
    _live_attempts = 0;
    _live_at = -1;
  }

  // Call before reading the sockets. A long gap means that the console slept:
  // the outage began then, not when the dead socket is noticed.
  void tick(int64_t now) {
    if (_last_tick >= 0 && now - _last_tick > 30000) {
      _slept_at = _last_tick;
      _woke_at = now;
    }
    _last_tick = now;
  }

  void voiceConnected(int64_t now) {
    if (!_wanted || (_connected_at >= 0 && _lost_at < 0)) return;
    _connected_at = now;
    _lost_at = -1;
    _waiting = false;
    _live_attempts = 0;
    if (liveWanted()) _live_at = now + 3000;
  }

  // True when the channel will be joined again. Only a session that worked is
  // recovered: a first join that fails is reported to the user.
  bool voiceLost(bool may_retry, int64_t now) {
    if (!_wanted || _connected_at < 0 || !may_retry) {
      clear();
      return false;
    }
    if (_lost_at < 0) {
      if (now - _connected_at >= kStable) _attempts = 0;
      _lost_at = _woke_at >= 0 && now - _woke_at < kStable ? _slept_at : now;
    }
    if (_attempts >= kVoiceAttempts || expired(now)) {
      const bool too_long = expired(now);
      clear();
      _too_long = too_long;
      return false;
    }
    static constexpr int64_t delays[kVoiceAttempts] = {
        3000, 5000, 10000, 20000, 30000, 60000, 60000, 60000};
    _waiting = true;
    _next = now + delays[_attempts];
    _live_at = -1;
    return true;
  }

  // The Gateway dropped during an attempt: it does not count.
  bool attemptInterrupted(int64_t now) {
    if (!recovering() || _waiting) return false;
    if (_attempts > 0) --_attempts;
    _waiting = true;
    _next = now;
    return true;
  }

  void gatewayBack(int64_t now) {
    // Not at once: the client first tells Discord that the old session is over.
    if (_waiting) _next = now + 2000;
  }

  bool voiceDue(int64_t now) {
    if (!_waiting || now < _next) return false;
    _waiting = false;
    ++_attempts;
    return true;
  }

  bool recovering() const { return _wanted && _lost_at >= 0; }
  bool expired(int64_t now) const {
    return recovering() && now - _lost_at > kMaxOutage;
  }

  // Why the last voiceLost() gave up.
  bool tooLong() const { return _too_long; }

  bool liveWanted() const { return _live_wanted && _live_ok; }

  void liveStarted(int64_t now) {
    if (!_live_wanted) return;
    _live_ok = true;
    _live_since = now;
  }

  // The stream closed while the voice session goes on.
  bool liveLost(int64_t now) {
    if (liveWanted() && _live_since >= 0 && now - _live_since >= kStable)
      _live_attempts = 0;
    if (!liveWanted() || _live_attempts >= kLiveAttempts) {
      userLive(false);
      return false;
    }
    _live_since = -1;
    // Never at once: Discord still has to announce the end of the old stream,
    // which has the same name as the new one.
    _live_at = now + 5000 * (_live_attempts + 1);
    return true;
  }

  bool liveDue(int64_t now) {
    if (!liveWanted() || recovering() || _live_at < 0 || now < _live_at)
      return false;
    _live_at = -1;
    ++_live_attempts;
    return true;
  }

 private:
  bool _wanted = false, _waiting = false, _too_long = false;
  bool _live_wanted = false, _live_ok = false;
  int _attempts = 0, _live_attempts = 0;
  int64_t _connected_at = -1, _lost_at = -1, _next = -1;
  int64_t _live_at = -1, _live_since = -1;
  int64_t _last_tick = -1, _slept_at = -1, _woke_at = -1;
};
