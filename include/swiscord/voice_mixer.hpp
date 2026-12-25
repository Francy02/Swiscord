#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

// Per-speaker jitter buffer and mixer. Interleaved stereo, 48 kHz.
// No platform dependencies: tests/test_voice_mixer.py builds it on the host.
// Not thread safe, the owner serializes access.
class VoiceMixer {
 public:
  static constexpr size_t channels = 2;
  static constexpr size_t frame_samples = 960 * channels;        // 20 ms
  static constexpr size_t start_samples = 4 * frame_samples;     // 80 ms
  static constexpr size_t max_samples = 10 * frame_samples;      // 200 ms
  static constexpr size_t fade_frames = 240;                     // 5 ms
  static constexpr unsigned burst_mixes = 4;      // Play short bursts too.
  static constexpr unsigned gap_mixes = 25;       // Pause under 500 ms.
  static constexpr unsigned idle_mixes = 250;     // Forget after 5 s.

  struct Stats {
    uint32_t packets = 0;
    uint32_t starts = 0;
    uint32_t gaps = 0;  // Short pauses, usually late or lost packets.
    uint32_t trims = 0;
  };

  void push(uint32_t ssrc, const int16_t *samples, size_t count) {
    count -= count % channels;
    if (!samples || !count) return;
    count = std::min(count, max_samples);

    Source &source = _sources[ssrc];
    source.waited = 0;
    ++_stats.packets;
    source.data.insert(source.data.end(), samples, samples + count);
    if (source.data.size() > max_samples) trim(source);
  }

  // Adds up every speaker. gain(ssrc) returns the volume of one speaker.
  template <typename Gain>
  void mix(int16_t *out, Gain gain) {
    int32_t sum[frame_samples] = {0};

    for (auto it = _sources.begin(); it != _sources.end();) {
      Source &source = it->second;
      if (!source.playing) ++source.silent;
      if (source.data.empty()) {
        if (source.silent > idle_mixes) {
          it = _sources.erase(it);
          continue;
        }
      } else {
        render(source, sum, gain(it->first));
      }
      ++it;
    }

    for (size_t i = 0; i < frame_samples; ++i) {
      out[i] = static_cast<int16_t>(
          std::clamp<int32_t>(sum[i], INT16_MIN, INT16_MAX));
    }
  }

  // Bridges the short pauses between two words.
  bool speaking(uint32_t ssrc) const {
    const auto it = _sources.find(ssrc);
    return it != _sources.end() && it->second.played &&
           (it->second.playing || it->second.silent <= 12);
  }

  const Stats &stats() const { return _stats; }

 private:
  struct Source {
    std::vector<int16_t> data;
    bool playing = false;
    bool played = false;
    unsigned waited = 0;  // Mixes since the last packet.
    unsigned silent = 0;  // Mixes since playback stopped.
  };

  std::map<uint32_t, Source> _sources;
  Stats _stats;

  void render(Source &source, int32_t *sum, float gain) {
    bool fade_in = false;
    if (!source.playing) {
      if (source.data.size() < start_samples &&
          ++source.waited < burst_mixes) {
        return;
      }
      if (source.played && source.silent <= gap_mixes) ++_stats.gaps;
      source.playing = source.played = true;
      source.silent = 0;
      fade_in = true;
      ++_stats.starts;
    }

    const size_t count = std::min(source.data.size(), frame_samples);
    const size_t frames = count / channels;
    // The next frame may not be there: decide now, so this one ends softly.
    const bool fade_out = source.data.size() < 2 * frame_samples;

    for (size_t frame = 0; frame < frames; ++frame) {
      float level = gain;
      if (fade_in && frame < fade_frames) {
        level *= static_cast<float>(frame) / fade_frames;
      }
      if (fade_out && frames - frame <= fade_frames) {
        level *= static_cast<float>(frames - frame - 1) / fade_frames;
      }
      for (size_t c = 0; c < channels; ++c) {
        sum[frame * channels + c] +=
            static_cast<int32_t>(source.data[frame * channels + c] * level);
      }
    }
    source.data.erase(source.data.begin(), source.data.begin() + count);

    if (fade_out) {
      // Collect a new reserve before playing again.
      source.playing = false;
      source.waited = 0;
    }
  }

  // Late packets arrived together: drop the oldest audio, blending the splice.
  void trim(Source &source) {
    const size_t drop = source.data.size() - start_samples;
    for (size_t frame = 0; frame < fade_frames; ++frame) {
      const float level = static_cast<float>(frame) / fade_frames;
      for (size_t c = 0; c < channels; ++c) {
        const size_t i = frame * channels + c;
        source.data[drop + i] = static_cast<int16_t>(
            source.data[i] * (1.0f - level) + source.data[drop + i] * level);
      }
    }
    source.data.erase(source.data.begin(), source.data.begin() + drop);
    ++_stats.trims;
  }
};
