#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <swiscord/game_audio_feed.hpp>
#include <vector>

namespace Swiscord {

// Rewrites an SPS (NAL header included, no start code) so that WebRTC receivers
// leave it untouched. They complete a missing bitstream_restriction before DAVE
// decryption, which breaks every key frame. Returns false if it is unsupported.
inline bool receiverSafeSps(const uint8_t *nal, size_t size,
                            std::vector<uint8_t> &out,
                            unsigned *frameNumBits = nullptr) {
  if (!nal || size < 5 || size > 255 || (nal[0] & 0x1F) != 7) return false;
  std::vector<uint8_t> in;
  for (size_t i = 1, zeros = 0; i < size; ++i) {
    if (zeros >= 2 && nal[i] == 3) { zeros = 0; continue; }
    zeros = nal[i] ? 0 : zeros + 1;
    in.push_back(nal[i]);
  }
  std::vector<bool> bits;
  size_t pos = 0;
  bool ok = true;
  auto put = [&](uint32_t v, unsigned n) {
    while (n--) bits.push_back((v >> n) & 1);
  };
  auto read = [&](unsigned n) {
    uint32_t v = 0;
    while (n--) {
      if (pos >= in.size() * 8) { ok = false; return 0u; }
      v = (v << 1) | ((in[pos / 8] >> (7 - pos % 8)) & 1);
      ++pos;
    }
    return v;
  };
  auto copy = [&](unsigned n) { const uint32_t v = read(n); put(v, n); return v; };
  auto readUE = [&]() {
    unsigned zeros = 0;
    while (ok && !read(1)) if (++zeros > 31) ok = false;
    return ok ? (1u << zeros) - 1 + (zeros ? read(zeros) : 0) : 0u;
  };
  auto putUE = [&](uint32_t v) {
    unsigned n = 0;
    while (((v + 1) >> n) > 1) ++n;
    put(0, n);
    put(v + 1, n + 1);
  };
  auto copyUE = [&]() { const uint32_t v = readUE(); if (ok) putUE(v); return v; };

  const uint32_t profile = copy(8);
  copy(16);  // constraints, level
  copyUE();  // id
  if (profile == 100 || profile == 110 || profile == 122) {
    if (copyUE() == 3) return false;
    copyUE(); copyUE(); copy(1);
    if (copy(1)) return false;  // scaling lists
  } else if (profile != 66 && profile != 77) {
    return false;
  }
  const uint32_t frameNum = copyUE() + 4;
  const uint32_t poc = copyUE();
  if (poc == 0) copyUE();
  else if (poc == 1) return false;
  const uint32_t refs = copyUE();
  copy(1); copyUE(); copyUE();
  if (!copy(1)) copy(1);
  copy(1);
  if (copy(1)) for (int i = 0; i < 4; ++i) copyUE();
  const bool vui = read(1);
  put(1, 1);
  bool restriction = false;
  if (!vui) {
    put(0, 8);
  } else {
    if (copy(1) && copy(8) == 255) copy(32);
    if (copy(1)) copy(1);
    if (copy(1)) { copy(4); if (copy(1)) copy(24); }
    if (copy(1)) { copyUE(); copyUE(); }
    if (copy(1)) { copy(32); copy(32); copy(1); }
    if (copy(1) || copy(1)) return false;  // HRD parameters
    copy(1);
    restriction = read(1);
  }
  put(1, 1);
  if (restriction) {
    copy(1); copyUE(); copyUE(); copyUE(); copyUE();
    readUE(); readUE();
  } else {
    put(1, 1); putUE(2); putUE(1); putUE(16); putUE(16);
  }
  putUE(0);     // max_num_reorder_frames
  putUE(refs);  // max_dec_frame_buffering
  put(1, 1);
  while (bits.size() % 8) bits.push_back(false);
  if (!ok || frameNum > 16) return false;
  if (frameNumBits) *frameNumBits = frameNum;

  out.assign(1, nal[0]);
  for (size_t i = 0, zeros = 0; i < bits.size(); i += 8) {
    uint8_t byte = 0;
    for (size_t b = 0; b < 8; ++b) byte = (byte << 1) | (bits[i + b] ? 1 : 0);
    if (zeros >= 2 && byte <= 3) { out.push_back(3); zeros = 0; }
    zeros = byte ? 0 : zeros + 1;
    out.push_back(byte);
  }
  return true;
}

// Turns recorder slices into frames for a stream: headers before each key
// frame, a continuous 90 kHz clock, and a still picture while the game is
// suspended. Not thread safe: the owner serializes the calls.
inline uint32_t sliceFrameNum(const uint8_t *nal, size_t size, unsigned bits) {
  // first_mb_in_slice, slice_type and pic_parameter_set_id come first.
  size_t pos = 8;
  auto bit = [&]() {
    const uint32_t v = pos / 8 < size ? (nal[pos / 8] >> (7 - pos % 8)) & 1 : 1;
    ++pos;
    return v;
  };
  for (int i = 0; i < 3; ++i) {
    unsigned zeros = 0;
    while (!bit()) ++zeros;
    pos += zeros;
  }
  uint32_t v = 0;
  while (bits--) v = (v << 1) | bit();
  return v;
}

class GameVideoFeed {
 public:
  using Sink = std::function<void(const uint8_t *annexB, size_t size,
                                  size_t spsLen, size_t ppsLen, uint32_t ts90k)>;
  static constexpr size_t kHeadroom = 1024;
  static constexpr uint64_t kPauseUs = 1000000;

  void start(Sink sink, uint64_t nowUs) {
    _sink = std::move(sink);
    _origin = nowUs;
    _time = _last_stamp = _last_sent = 0;
    _need_key = true;
    _paused = false;
    _frames = _keys = _stills = _pauses = _gaps = _skipped = 0;
    _still.clear();
  }
  void stop() {
    _sink = nullptr;
    _still.clear();
    _still.shrink_to_fit();
  }
  bool active() const { return static_cast<bool>(_sink); }
  // For the audio, whose blocks carry stamps of the same recorder clock.
  GameMediaClock clock() const {
    return {_sink && _frames && !_paused,
            static_cast<int64_t>(_time) - static_cast<int64_t>(_last_stamp), _origin};
  }
  bool paused() const { return _paused; }
  uint32_t frames() const { return _frames; }
  uint32_t keys() const { return _keys; }
  uint32_t stills() const { return _stills; }
  uint32_t pauses() const { return _pauses; }
  uint32_t gaps() const { return _gaps; }
  uint32_t skipped() const { return _skipped; }
  const std::vector<uint8_t> &sps() const { return _sps; }

  // One recorder read. "data" needs kHeadroom writable bytes before it.
  void onSlice(uint8_t *data, size_t size, uint64_t stampUs, uint64_t nowUs) {
    if (!_sink || size < 5) return;
    const size_t code = !std::memcmp(data, "\0\0\0\1", 4) ? 4 :
                        !std::memcmp(data, "\0\0\1", 3) ? 3 : 0;
    if (!code) return;
    uint8_t *nal = data + code;
    const size_t length = size - code;
    const unsigned type = nal[0] & 0x1F;
    if (type == 7) { if (!receiverSafeSps(nal, length, _sps, &_frame_num_bits)) _sps.clear(); return; }
    if (type == 8) { if (length < 256) _pps.assign(nal, nal + length); return; }
    if (type != 5 && type != 1) return;
    if (type == 5 && _sps.empty()) return;

    // A frame built on a missing one spreads corruption: hold the picture until
    // the next key frame instead. The clock check guards against streams that
    // number their frames differently.
    const uint32_t number = sliceFrameNum(nal, length, _frame_num_bits);
    if (type == 1 && !_need_key && number != _next_number &&
        stampUs - _last_read > 45000) {
      ++_gaps;
      _need_key = true;
    }
    _last_read = stampUs;
    if (nal[0] & 0x60) _next_number = (number + 1) & ((1u << _frame_num_bits) - 1);
    if (type == 1 && _need_key) { ++_skipped; return; }

    // Follow the recorder clock; re-anchor to wall time after any break.
    const uint64_t wall = nowUs - _origin;
    const uint64_t step = stampUs - _last_stamp;
    if (!_frames || _paused || stampUs <= _last_stamp || step > kPauseUs)
      _time = std::max(wall, _time + 1000);
    else
      _time += step;
    _last_stamp = stampUs;
    _last_sent = nowUs;
    _paused = false;

    size_t sps = 0, pps = 0;
    uint8_t *frame = nal - 4;
    std::memcpy(frame, "\0\0\0\1", 4);
    if (type == 5) {
      sps = _sps.size();
      pps = _pps.size();
      frame -= 8 + sps + pps;
      std::memcpy(frame, "\0\0\0\1", 4);
      std::memcpy(frame + 4, _sps.data(), sps);
      std::memcpy(frame + 4 + sps, "\0\0\0\1", 4);
      std::memcpy(frame + 8 + sps, _pps.data(), pps);
      _need_key = false;
      ++_keys;
      _still.assign(frame, nal + length);
      _still_sps = sps;
      _still_pps = pps;
    }
    ++_frames;
    _sink(frame, nal + length - frame, sps, pps, static_cast<uint32_t>(_time * 9 / 100));
  }

  // Call often. While no slice arrives, repeats the last key frame every second
  // so that viewers keep a picture; then the video restarts from a key frame.
  void onIdle(uint64_t nowUs) {
    if (!_sink || _still.empty() || nowUs < _last_sent + kPauseUs) return;
    if (!_paused) { _paused = true; ++_pauses; }
    _need_key = true;
    _last_sent = nowUs;
    _time = std::max(nowUs - _origin, _time + 1000);
    ++_stills;
    _sink(_still.data(), _still.size(), _still_sps, _still_pps,
          static_cast<uint32_t>(_time * 9 / 100));
  }

 private:
  Sink _sink;
  // Headers of the Switch 1 recorder, used until the stream repeats them.
  std::vector<uint8_t> _sps = {0x67, 0x64, 0x0C, 0x20, 0xAC, 0x2B, 0x40, 0x28, 0x02,
                               0xDD, 0x35, 0x01, 0x0D, 0x01, 0xE0, 0x80};
  std::vector<uint8_t> _pps = {0x68, 0xEE, 0x3C, 0xB0};
  std::vector<uint8_t> _still;
  size_t _still_sps = 0, _still_pps = 0;
  uint64_t _origin = 0, _time = 0, _last_stamp = 0, _last_sent = 0;
  bool _need_key = true, _paused = false;
  unsigned _frame_num_bits = 8;
  uint32_t _next_number = 0;
  uint64_t _last_read = 0;
  uint32_t _frames = 0, _keys = 0, _stills = 0, _pauses = 0, _gaps = 0, _skipped = 0;

 public:
  GameVideoFeed() {
    std::vector<uint8_t> safe;
    if (receiverSafeSps(_sps.data(), _sps.size(), safe, &_frame_num_bits)) _sps = safe;
  }
};

}  // namespace Swiscord
