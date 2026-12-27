#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

// Short sounds over the voices: someone comes in, a mention, the microphone.
// They are ours, made of a few notes. A WAV file with the name of the sound in
// /config/swiscord/sounds/ takes its place.
// No platform dependencies: tests/test_alerts.py builds it on the host.
enum class Sound : int {
  Join, Leave, Mention, Mute, Unmute, Deafen, Undeafen, StreamOn, StreamOff,
  Ring,     // somebody is calling us
  Calling,  // we are calling: it rings on the other side
  Count
};

inline const char *sound_name(Sound sound) {
  constexpr const char *names[] = {"join",      "leave",    "mention",
                                   "mute",      "unmute",   "deafen",
                                   "undeafen",  "stream_on", "stream_off",
                                   "ring",      "calling"};
  static_assert(std::size(names) == static_cast<size_t>(Sound::Count));
  return names[static_cast<int>(sound)];
}

class SoundBoard {
 public:
  static constexpr int rate = 48000;
  static constexpr size_t max_playing = 4;
  static constexpr size_t max_seconds = 3;
  static constexpr size_t max_file = 640 * 1024;

  // delay_ms: how long to wait before the first note.
  void play(Sound sound, int delay_ms = 0) {
    Playing item;
    item.sound = sound;
    item.at = -delay_ms * (rate / 1000);
    for (const Note &note : notes(sound)) {
      if (note.hz <= 0) continue;
      const int start = note.start_ms * (rate / 1000);
      const int length = note.length_ms * (rate / 1000);
      // Wood under a soft mallet: a round note that dies away, warm because its
      // two halves are not quite the same, and at the start a little of the ones
      // above it.
      item.tones.emplace_back(note.hz * 0.9985f, note.level * 0.55f, start, length);
      item.tones.emplace_back(note.hz * 1.0015f, note.level * 0.45f, start, length);
      item.tones.emplace_back(note.hz * 2, note.level * 0.10f, start, length / 2);
      item.tones.emplace_back(note.hz * 4, note.level * 0.025f, start, length / 6);
      item.length = std::max(item.length, start + length);
    }
    add(std::move(item));
  }

  // Interleaved stereo at 48 kHz.
  void play(std::vector<int16_t> samples, int delay_ms = 0,
            Sound sound = Sound::Count) {
    Playing item;
    item.sound = sound;
    item.at = -delay_ms * (rate / 1000);
    item.length = static_cast<int>(samples.size() / 2);
    item.samples = std::move(samples);
    if (item.length > 0) add(std::move(item));
  }

  bool playing() const {
    std::scoped_lock lock(_mutex);
    return !_playing.empty();
  }

  void clear() {
    std::scoped_lock lock(_mutex);
    _playing.clear();
  }

  // It fades away in 40 ms.
  void stop(Sound sound) {
    std::scoped_lock lock(_mutex);
    for (Playing &item : _playing) {
      if (item.sound != sound || item.fading) continue;
      item.fading = true;
      item.length = item.at < 0 ? item.at  // not started yet
                                : std::min(item.length, item.at + fade);
    }
  }

  // Added to what is already there.
  void mix(int16_t *out, size_t frames) {
    std::scoped_lock lock(_mutex);
    if (_playing.empty()) return;
    for (size_t i = 0; i < frames; ++i) {
      float left = 0, right = 0;
      for (Playing &item : _playing) {
        if (item.at >= item.length) continue;
        if (item.at < 0) {
          ++item.at;
          continue;
        }
        const float level =
            item.fading ? std::min(1.f, float(item.length - item.at) / fade)
                        : 1.f;
        if (item.samples.empty()) {
          float both = 0;
          for (Tone &tone : item.tones) both += tone.next(item.at);
          left += both * level;
          right += both * level;
        } else {
          left += item.samples[item.at * 2] * level;
          right += item.samples[item.at * 2 + 1] * level;
        }
        ++item.at;
      }
      out[i * 2] = clip(out[i * 2] + left);
      out[i * 2 + 1] = clip(out[i * 2 + 1] + right);
    }
    _playing.erase(std::remove_if(_playing.begin(), _playing.end(),
                                  [](const Playing &item) {
                                    return item.at >= item.length;
                                  }),
                   _playing.end());
  }

  // PCM 16 bit, mono or stereo. Anything else is refused.
  static bool wav(const std::string &file, std::vector<int16_t> &out) {
    const auto number = [&file](size_t at, int bytes) {
      uint32_t value = 0;
      for (int i = 0; i < bytes; ++i)
        value |= static_cast<uint32_t>(static_cast<uint8_t>(file[at + i]))
                 << (8 * i);
      return value;
    };
    if (file.size() < 12 || file.compare(0, 4, "RIFF") ||
        file.compare(8, 4, "WAVE"))
      return false;
    uint32_t channels = 0, hz = 0;
    for (size_t at = 12; at + 8 <= file.size();) {
      const size_t data = at + 8;
      const size_t size =
          std::min<size_t>(number(at + 4, 4), file.size() - data);
      if (!file.compare(at, 4, "fmt ")) {
        if (size < 16) return false;
        channels = number(data + 2, 2);
        hz = number(data + 4, 4);
        const uint32_t format = number(data, 2);
        if ((format != 1 && format != 0xFFFE) || number(data + 14, 2) != 16 ||
            channels < 1 || channels > 2 || hz < 8000 || hz > 96000)
          return false;
      } else if (!file.compare(at, 4, "data")) {
        if (!channels) return false;
        const size_t frames = size / (2 * channels);
        if (!frames) return false;
        const size_t wanted = std::min<size_t>(
            static_cast<uint64_t>(frames) * rate / hz, max_seconds * rate);
        const auto sample = [&](size_t frame, uint32_t channel) {
          frame = std::min(frame, frames - 1);
          return static_cast<float>(static_cast<int16_t>(number(
              data + (frame * channels + channel % channels) * 2, 2)));
        };
        out.clear();
        out.reserve(wanted * 2);
        for (size_t i = 0; i < wanted; ++i) {
          const double place = static_cast<double>(i) * hz / rate;
          const size_t frame = static_cast<size_t>(place);
          const float part = static_cast<float>(place - frame);
          for (uint32_t c = 0; c < 2; ++c)
            out.push_back(clip(sample(frame, c) * (1 - part) +
                               sample(frame + 1, c) * part));
        }
        return !out.empty();
      }
      at = data + size + (size & 1);
    }
    return false;
  }

 private:
  static constexpr int fade = rate / 25;

  struct Note {
    float hz;
    int start_ms, length_ms;
    float level;
  };

  // A sine made with two multiplications for each sample.
  class Tone {
   public:
    Tone(float hz, float level, int start, int length)
        : _start(start), _length(std::max(length, 1)), _level(level) {
      const double step = 2 * 3.14159265358979 * hz / rate;
      _turn = 2 * std::cos(step);
      _last = -std::sin(step);
      _decay = static_cast<float>(std::pow(0.02, 1.0 / _length));
    }
    float next(int at) {
      const int i = at - _start;
      if (i < 0 || i >= _length) return 0;
      const double value = i == 0 ? 0 : _turn * _now - _last;
      if (i) _last = _now;
      _now = value;
      float level = _level * 32767 * _fade;
      _fade *= _decay;
      level *= smooth(i / 432.f);               // 9 ms: no click at the start
      level *= smooth((_length - i) / 1920.f);  // 40 ms
      return static_cast<float>(value) * level;
    }

   private:
    static float smooth(float x) { return x >= 1 ? 1 : x * x * (3 - 2 * x); }
    int _start, _length;
    float _level, _decay = 1, _fade = 1;
    double _turn = 0, _last = 0, _now = 0;
  };

  struct Playing {
    std::vector<Tone> tones;
    std::vector<int16_t> samples;
    int at = 0, length = 0;
    Sound sound = Sound::Count;
    bool fading = false;
  };

  mutable std::mutex _mutex;
  std::vector<Playing> _playing;

  void add(Playing item) {
    std::scoped_lock lock(_mutex);
    if (_playing.size() >= max_playing) _playing.erase(_playing.begin());
    _playing.push_back(std::move(item));
  }

  static int16_t clip(float value) {
    return static_cast<int16_t>(std::clamp(value, -32768.f, 32767.f));
  }

  static std::array<Note, 6> notes(Sound sound) {
    switch (sound) {
      case Sound::Join:
        return {{{392.00f, 0, 260, 0.17f}, {523.25f, 95, 460, 0.17f}}};
      case Sound::Leave:
        return {{{440.00f, 0, 260, 0.16f}, {329.63f, 95, 460, 0.17f}}};
      case Sound::Mention:
        return {{{493.88f, 0, 300, 0.19f}, {659.26f, 90, 560, 0.17f}}};
      case Sound::Mute:
        return {{{392.00f, 0, 150, 0.14f}, {293.66f, 65, 240, 0.15f}}};
      case Sound::Unmute:
        return {{{293.66f, 0, 150, 0.15f}, {392.00f, 65, 240, 0.14f}}};
      case Sound::Deafen:
        return {{{392.00f, 0, 150, 0.13f}, {293.66f, 65, 170, 0.14f},
                 {246.94f, 130, 280, 0.16f}}};
      case Sound::Undeafen:
        return {{{246.94f, 0, 150, 0.16f}, {293.66f, 65, 170, 0.14f},
                 {392.00f, 130, 280, 0.13f}}};
      case Sound::StreamOn:
        return {{{392.00f, 0, 220, 0.14f}, {493.88f, 85, 240, 0.14f},
                 {587.33f, 170, 520, 0.15f}}};
      case Sound::StreamOff:
        return {{{587.33f, 0, 220, 0.13f}, {493.88f, 85, 240, 0.14f},
                 {392.00f, 170, 480, 0.15f}}};
      case Sound::Ring:
        // Twice the same three notes, the last one longer: it is repeated until
        // somebody answers.
        return {{{659.26f, 0, 300, 0.22f}, {783.99f, 150, 300, 0.21f},
                 {1046.50f, 300, 420, 0.20f}, {659.26f, 640, 300, 0.22f},
                 {783.99f, 790, 300, 0.21f}, {1046.50f, 940, 900, 0.20f}}};
      case Sound::Calling:
        return {{{349.23f, 0, 420, 0.11f}, {440.00f, 210, 620, 0.11f}}};
      default:
        return {};
    }
  }
};

// Whoever has the audio output mixes it in.
inline SoundBoard &sound_board() {
  static SoundBoard board;
  return board;
}
