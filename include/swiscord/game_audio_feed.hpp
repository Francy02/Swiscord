#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>

namespace Swiscord {

// Places the recorder's clock on the timeline of the video being sent.
struct GameMediaClock {
  bool valid = false;    // false before the first frame and during pauses
  int64_t offset = 0;    // media time = recorder stamp + offset, microseconds
  uint64_t origin = 0;   // system time of media time zero
};

// Turns the recorder's PCM blocks (48 kHz stereo) into 20 ms Opus packets on the
// same timeline as the video. Independent of the console, for host tests.
class GameAudioFeed {
 public:
  static constexpr size_t kFrame = 960, kMaxPacket = 1000;
  // Viewers hold the video for at least 500 ms but the audio for much less:
  // sending it later keeps them together even if they do not synchronize them,
  // and hides from them whatever delays us for less than this.
  static constexpr uint64_t kDelayUs = 410000;
  static constexpr uint64_t kLateUs = 300000;  // after its turn

  // Encodes kFrame stereo samples; returns the size, or <= 0 on failure.
  using Encoder = std::function<int(const int16_t *pcm, uint8_t *out, int capacity)>;
  using Sink = std::function<void(const uint8_t *opus, size_t size, uint32_t ts48k,
                                  uint64_t mediaUs)>;

  void start(Encoder encoder, Sink sink) {
    _encoder = std::move(encoder);
    _sink = std::move(sink);
    _queue.clear();
    _fill = 0;
    _started = false;
    _rebase = true;
    _fill_time = _samples = 0;
    _sent = _dropped = _jumps = 0;
  }
  void stop() {
    _sink = nullptr;
    _encoder = nullptr;
    _queue.clear();
  }
  bool active() const { return static_cast<bool>(_sink); }
  uint32_t sent() const { return _sent; }
  uint32_t dropped() const { return _dropped; }
  uint32_t jumps() const { return _jumps; }

  void onBlock(const int16_t *pcm, size_t frames, uint64_t stampUs,
               const GameMediaClock &clock, uint64_t nowUs) {
    if (!_sink) return;
    const int64_t time = static_cast<int64_t>(stampUs) + clock.offset;
    // Without a picture there is nothing to hear; old blocks are a backlog.
    if (!clock.valid || time < 0 ||
        clock.origin + time + kDelayUs + kLateUs < nowUs) {
      ++_dropped;
      _fill = 0;
    } else {
      const int64_t expected = _fill_time + static_cast<int64_t>(_fill * 1000 / 48);
      const int64_t error = time - expected;
      if (error > 100000 || error < -100000) {
        _fill = 0;
        _rebase = true;
      }
      if (!_fill) _fill_time = time;
      while (frames) {
        const size_t n = frames < kFrame - _fill ? frames : kFrame - _fill;
        std::memcpy(_pcm + _fill * 2, pcm, n * 2 * sizeof(int16_t));
        pcm += n * 2;
        frames -= n;
        _fill += n;
        if (_fill == kFrame) {
          encode(clock.origin);
          _fill = 0;
          _fill_time += 20000;
        }
      }
    }
    flush(nowUs);
  }

  // When flush() has something to send, 0 = never.
  uint64_t due() const { return _queue.empty() ? 0 : _queue.front().due; }

  // Sends what has come to its turn. Call it also between two blocks.
  void flush(uint64_t nowUs) {
    while (_sink && !_queue.empty() && _queue.front().due <= nowUs) {
      const Packet &packet = _queue.front();
      if (packet.due + kLateUs < nowUs) {
        ++_dropped;  // left over from before a pause
      } else {
        ++_sent;
        _sink(packet.data, packet.size, packet.timestamp, packet.time);
      }
      _queue.pop_front();
    }
  }

 private:
  struct Packet {
    uint8_t data[kMaxPacket];
    size_t size;
    uint32_t timestamp;
    uint64_t time, due;
  };

  void encode(uint64_t origin) {
    // Count samples, so that playback is seamless. The console's audio runs about
    // 0.15% slower than its clock: the sender reports carry the exact time, and
    // only a real break, as after a pause, moves the timestamp.
    if (_rebase) {
      if (_started) ++_jumps;
      _started = true;
      _rebase = false;
      _samples = _fill_time * 48 / 1000;
    }
    _queue.emplace_back();
    Packet &packet = _queue.back();
    const int size = _encoder(_pcm, packet.data, kMaxPacket);
    packet.timestamp = static_cast<uint32_t>(_samples);
    packet.time = static_cast<uint64_t>(_fill_time);
    packet.due = origin + packet.time + kDelayUs;
    _samples += kFrame;
    if (size <= 0 || _queue.size() > 50) {
      _queue.pop_back();
      ++_dropped;
    } else {
      packet.size = static_cast<size_t>(size);
    }
  }

  Encoder _encoder;
  Sink _sink;
  std::deque<Packet> _queue;
  int16_t _pcm[kFrame * 2];
  size_t _fill = 0;
  int64_t _fill_time = 0, _samples = 0;
  bool _started = false, _rebase = true;
  uint32_t _sent = 0, _dropped = 0, _jumps = 0;
};

}  // namespace Swiscord
