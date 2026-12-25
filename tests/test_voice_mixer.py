#!/usr/bin/env python3
"""Voice jitter buffer: continuous output, late packets, bursts, gaps and mixing."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]

harness = r'''
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <swiscord/voice_mixer.hpp>

using Frame = std::vector<int16_t>;
constexpr size_t N = VoiceMixer::frame_samples;
constexpr size_t S = VoiceMixer::start_samples / N;
auto unity = [](uint32_t) { return 1.0f; };

struct Tone {
  size_t t = 0;
  Frame next(size_t samples = N) {
    Frame f(samples);
    for (size_t i = 0; i < samples; i += 2, ++t)
      f[i] = f[i + 1] = std::lround(8000 * std::sin(t * 2 * M_PI * 220 / 48000));
    return f;
  }
};
void push(VoiceMixer& m, const Frame& f, uint32_t id = 1) { m.push(id, f.data(), f.size()); }
Frame mix(VoiceMixer& m) { Frame f(N); m.mix(f.data(), unity); return f; }
void append(Frame& all, const Frame& f) { all.insert(all.end(), f.begin(), f.end()); }
// Largest jump between neighbouring samples of one channel: clicks are large.
int jump(const Frame& f) {
  int top = 0;
  for (size_t i = 2; i < f.size(); ++i) top = std::max(top, std::abs(f[i] - f[i - 2]));
  return top;
}
constexpr int smooth = 420;  // The tone itself moves by at most 231 a sample.

int main() {
  {  // Steady input comes out unchanged after the start.
    VoiceMixer m; Tone in, ref; Frame out, want;
    for (int i = 0; i < 200; ++i) { push(m, in.next()); append(out, mix(m)); append(want, ref.next()); }
    size_t skip = (S - 1) * N;
    for (size_t i = VoiceMixer::fade_frames * 2; i + skip < out.size(); ++i) assert(out[i + skip] == want[i]);
    assert(m.stats().starts == 1 && m.stats().gaps == 0 && m.stats().trims == 0);
    assert(jump(out) < smooth);
  }
  {  // Packets up to 40 ms late are absorbed.
    VoiceMixer m; Tone in; Frame out;
    for (int i = 0; i < 300; ++i) {
      if (i % 3 == 2) for (int k = 0; k < 3; ++k) push(m, in.next());
      append(out, mix(m));
    }
    assert(m.stats().starts == 1 && m.stats().gaps == 0);
    assert(jump(out) < smooth);
  }
  {  // A long stall is one soft gap, the burst after it is trimmed, no clicks.
    VoiceMixer m; Tone in; Frame out;
    for (int i = 0; i < 50; ++i) { push(m, in.next()); append(out, mix(m)); }
    for (int i = 0; i < 20; ++i) append(out, mix(m));
    for (int i = 0; i < 20; ++i) push(m, in.next());
    for (int i = 0; i < 50; ++i) { push(m, in.next()); append(out, mix(m)); }
    assert(m.stats().starts == 2 && m.stats().gaps == 1 && m.stats().trims >= 1);
    assert(jump(out) < 1000);
  }
  {  // A burst shorter than the reserve is still heard, then silence.
    VoiceMixer m; Tone in; push(m, in.next());
    int heard = 0;
    for (int i = 0; i < 20; ++i) { Frame f = mix(m); for (int16_t s : f) heard |= s; if (i > 5) for (int16_t s : f) assert(!s); }
    assert(heard);
  }
  {  // Two speakers add up, volume applies, the sum clips instead of wrapping.
    VoiceMixer m; Frame loud(N, 30000), out(N);
    for (size_t i = 0; i < S; ++i) { push(m, loud, 1); push(m, loud, 2); }
    mix(m); m.mix(out.data(), unity);
    assert(out[N / 2] == 32767);
    m.mix(out.data(), [](uint32_t id) { return id == 1 ? 0.5f : 0.0f; });
    assert(out[0] == 15000);
  }
  {  // Odd sizes, null input and oversized input are safe.
    VoiceMixer m; Tone in; Frame big = in.next(N * 40);
    m.push(1, nullptr, 10); m.push(1, big.data(), 1); m.push(1, big.data(), big.size());
    for (int i = 0; i < 300; ++i) { push(m, in.next(i % 2 ? 962 : 958)); mix(m); }
    for (int i = 0; i < 600; ++i) mix(m);
    for (int16_t s : mix(m)) assert(!s);
  }
  std::puts("voice mixer ok");
}
'''

with tempfile.TemporaryDirectory() as directory:
    directory = Path(directory)
    (directory / "test.cpp").write_text(harness)
    subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize=address,undefined",
                    "-I", ROOT / "include", directory / "test.cpp", "-o", directory / "test"], check=True)
    subprocess.run([directory / "test"], check=True)
