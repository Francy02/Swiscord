#!/usr/bin/env python3
"""Game audio of Go Live: timing against the video, pauses and backlog."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
code = r"""
#include <swiscord/game_video_feed.hpp>
#include <cstdio>
#include <cstdlib>
#include <vector>
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
using namespace Swiscord;
struct Sent { uint32_t ts; uint64_t time, now; int16_t first; };
int main() {
  std::vector<Sent> sent;
  uint64_t now = 0;
  GameAudioFeed audio;
  int16_t total = 0;  // each stereo sample holds its own index
  std::vector<int16_t> pcm(2048);
  int fail = 0;
  audio.start([&](const int16_t *p, uint8_t *out, int capacity) {
      CHECK(capacity == 1000);
      for (int i = 1; i < 960; ++i) CHECK(int16_t(p[i * 2] - p[0]) == i && p[i * 2 + 1] == p[i * 2]);
      std::memcpy(out, p, 2);
      return fail ? -1 : 320;
    }, [&](const uint8_t *p, size_t n, uint32_t ts, uint64_t time) {
      CHECK(n == 320);
      int16_t first; std::memcpy(&first, p, 2);
      sent.push_back({ts, time, now, first});
    });
  auto block = [&](uint64_t stamp, const GameMediaClock &c) {
    for (int i = 0; i < 1024; ++i) pcm[i * 2] = pcm[i * 2 + 1] = total++;
    audio.onBlock(pcm.data(), 1024, stamp, c, now);
  };

  // Real video feed as the clock: 30 fps, recorder clock far from ours.
  GameVideoFeed video;
  const uint64_t kStamp = 900000000, kNow = 5000000;
  std::vector<uint8_t> memory(GameVideoFeed::kHeadroom + 64, 0x80);
  uint32_t videoTs = 0;
  now = kNow;
  video.start([&](const uint8_t *, size_t, size_t, size_t, uint32_t ts) { videoTs = ts; }, now);
  CHECK(!video.clock().valid);
  auto frame = [&](uint64_t at, bool key) {
    uint8_t *nal = memory.data() + GameVideoFeed::kHeadroom;
    std::memcpy(nal, "\0\0\0\1", 4);
    nal[4] = key ? 0x65 : 0x61;
    video.onSlice(nal, 60, kStamp + at, now);
  };
  // Before the first picture the audio is discarded.
  block(kStamp - 50000, video.clock());
  CHECK(sent.empty() && audio.dropped() == 1);

  double period = 1024e6 / 48000;
  auto play = [&](uint64_t from, uint64_t length) {
    double nextAudio = from; uint64_t nextVideo = from; int n = 0;
    for (uint64_t t = from; t < from + length; t += 1000) {
      now = kNow + 100000 + t;
      if (audio.due() && audio.due() <= now) audio.flush(now);
      if (t >= nextVideo) { frame(t, n++ % 15 == 0); nextVideo += 33333; }
      if (t >= nextAudio) { block(kStamp + uint64_t(nextAudio), video.clock()); nextAudio += period; }
    }
  };
  play(0, 5000000);
  CHECK(video.clock().valid && sent.size() > 225 && sent.size() < 238 && audio.jumps() == 0);
  for (size_t i = 1; i < sent.size(); ++i) {
    CHECK(sent[i].ts == sent[i - 1].ts + 960 && int16_t(sent[i].first - sent[i - 1].first) == 960);
    const int64_t drift = int64_t(sent[i].ts) * 1000 / 48 - int64_t(sent[i].time);
    CHECK(drift > -3000 && drift < 3000);
  }
  for (const Sent &s : sent) {  // same timeline as the video, sent about 410 ms later
    const int64_t late = int64_t(s.now) - int64_t(video.clock().origin + s.time);
    CHECK(late >= 410000 && late < 412000);
  }
  // Media time equals recorder time shifted by the first frame's position.
  CHECK(int64_t(sent[0].time) == int64_t(kStamp) + video.clock().offset);

  // HOME for 20 seconds: no audio; what waited before the pause is not played after it.
  const size_t before = sent.size();
  const uint32_t lastTs = sent.back().ts;
  for (int i = 0; i < 20; ++i) { now += 1000000; video.onIdle(now); }
  CHECK(!video.clock().valid);
  block(kStamp + 5010000, video.clock());
  CHECK(sent.size() == before);
  play(25000000, 3000000);
  CHECK(sent.size() > before + 123 && audio.jumps() == 1);
  CHECK(sent[before].ts > lastTs + 48000 * 19);
  CHECK(std::abs(int64_t(sent.back().ts) / 48 - int64_t(videoTs) / 90) < 500);
  for (size_t i = before; i < sent.size(); ++i) CHECK(sent[i].now - (video.clock().origin + sent[i].time) < 412000);

  // A backlog is skipped, encoder errors lose one packet each, stop() is final.
  const uint32_t dropped = audio.dropped();
  block(kStamp + 27000000, video.clock());
  CHECK(audio.dropped() == dropped + 1);
  fail = 1; play(28000000, 500000); fail = 0;
  CHECK(audio.dropped() > dropped + 20);
  play(28500000, 500000);
  CHECK(sent.back().ts > sent[sent.size() - 2].ts);
  // Ten minutes with the console's slow audio clock: no break in the sound, exact
  // media times, and the sending pace follows the video.
  period *= 1.0015;
  const size_t slow = sent.size();
  const uint32_t jumps = audio.jumps();
  play(29000000, 600000000);
  CHECK(audio.jumps() == jumps && sent.size() > slow + 29900);
  for (size_t i = slow + 1; i < sent.size(); ++i) {
    CHECK(sent[i].ts == sent[i - 1].ts + 960 && int16_t(sent[i].first - sent[i - 1].first) == 960);
    const int64_t late = int64_t(sent[i].now) - int64_t(video.clock().origin + sent[i].time);
    CHECK(late >= 410000 && late < 412000);
  }
  CHECK(int64_t(sent.back().time) - int64_t(sent.back().ts) * 1000 / 48 > 800000);  // the drift is real
  audio.stop();
  const size_t end = sent.size();
  play(630000000, 500000);
  CHECK(sent.size() == end && !audio.active());
  puts("Game audio timing tests passed");
}
"""
with tempfile.TemporaryDirectory(prefix="swiscord-game-audio-") as temp:
    cpp = Path(temp) / "audio.cpp"
    cpp.write_text(code)
    binary = Path(temp) / "audio"
    subprocess.run(["g++", "-std=c++17", "-O1", "-Wall", "-fsanitize=address,undefined",
                    "-I" + str(ROOT / "include"), str(cpp), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
