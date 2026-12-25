#!/usr/bin/env python3
"""End-to-end host test: encode, DAVE-encrypt with libdave, packetize, reassemble, DAVE-decrypt.

Only the AEAD primitive is replaced (no OpenSSL headers on the host): the stand-in still
authenticates every clear byte, which is what a receiver relies on.
"""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
DAVE = ROOT / "build/_deps/dave_source-src/cpp"
MLS = ROOT / "build/_deps/mls_source-src"
if not DAVE.exists():
    raise SystemExit("run a full build first: libdave sources are missing")
source = (ROOT / "third_party/sleepy-discord/src/voice_connection.cpp").read_text()


def method(signature):
    start = source.index(signature)
    pos = source.index("{", start)
    end, depth = pos + 1, 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


harness = r'''
#include <swiscord/game_video_feed.hpp>
#include <bytes/bytes.h>
#include "cryptor.h"
#include "decryptor.h"
#include "encryptor.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
using namespace discord::dave;

struct TestCryptor : ICryptor {
  static uint64_t mix(uint64_t h, uint8_t b) { return (h ^ b) * 1099511628211ull; }
  static uint64_t tag(ArrayView<const uint8_t> n, ArrayView<const uint8_t> a, const uint8_t* c, size_t s) {
    uint64_t h = 1469598103934665603ull;
    for (auto b : n) h = mix(h, b);
    for (auto b : a) h = mix(h, b);
    for (size_t i = 0; i < s; ++i) h = mix(h, c[i]);
    return h;
  }
  static uint8_t key(ArrayView<const uint8_t> n, size_t i) {
    uint64_t h = i * 0x9E3779B97F4A7C15ull;
    for (auto b : n) h = mix(h, b);
    return static_cast<uint8_t>(h >> 40);
  }
  bool Encrypt(ArrayView<uint8_t> out, ArrayView<const uint8_t> in, ArrayView<const uint8_t> n,
               ArrayView<const uint8_t> a, ArrayView<uint8_t> t) override {
    for (size_t i = 0; i < in.size(); ++i) out.data()[i] = in.data()[i] ^ key(n, i);
    const uint64_t h = tag(n, a, out.data(), in.size());
    std::memcpy(t.data(), &h, 8);
    return true;
  }
  bool Decrypt(ArrayView<uint8_t> out, ArrayView<const uint8_t> in, ArrayView<const uint8_t> t,
               ArrayView<const uint8_t> n, ArrayView<const uint8_t> a) override {
    const uint64_t h = tag(n, a, in.data(), in.size());
    if (std::memcmp(t.data(), &h, 8)) return false;
    for (size_t i = 0; i < in.size(); ++i) out.data()[i] = in.data()[i] ^ key(n, i);
    return true;
  }
};
namespace discord { namespace dave {
std::unique_ptr<ICryptor> CreateCryptor(const EncryptionKey&) { return std::make_unique<TestCryptor>(); }
} }
struct Ratchet : IKeyRatchet {
  EncryptionKey GetKey(KeyGeneration) noexcept override { return EncryptionKey(std::vector<uint8_t>(16, 7)); }
  void DeleteKey(KeyGeneration) noexcept override {}
  std::vector<uint8_t> GetDomainIdentity() const noexcept override { return {}; }
};

namespace Swiscord { struct DaveSession {
  Encryptor encryptor;
  bool encryptVideo(uint32_t ssrc, const uint8_t* f, size_t n, std::vector<uint8_t>& out) {
    out.resize(encryptor.GetMaxCiphertextByteSize(Video, n));
    size_t written = 0;
    const auto r = encryptor.Encrypt(Video, ssrc, MakeArrayView(f, n), MakeArrayView(out.data(), out.size()), &written);
    out.resize(written);
    return r == IEncryptor::ResultCode::Success;
  }
}; }
struct Packet { std::vector<uint8_t> data; bool marker; };
struct VoiceConnection {
  enum State : uint8_t { ABLE = 7 };
  static constexpr std::size_t videoGroup = 12;
  unsigned videoPauseMs = 0;
  State state = ABLE;
  bool videoEnabled = true;
  uint32_t sSRC = 1000, videoSSRC = 1001;
  std::unique_ptr<Swiscord::DaveSession> dave = std::make_unique<Swiscord::DaveSession>();
  std::vector<Packet> packets;
  struct { int frames = 0, notEncrypted = 0; uint32_t encryptUs = 0; } stats, *mediaStats = &stats;
  void sendVideoRtpPacket(const uint8_t* p, std::size_t n, uint32_t, bool m) { packets.push_back({{p, p + n}, m}); }
  void packetizeAndSendNal(const uint8_t*, std::size_t, uint32_t, bool, std::size_t&);
  void sendVideoFrame(const uint8_t*, std::size_t, std::size_t, std::size_t, uint32_t);
};
'''
checks = r'''
std::vector<uint8_t> readFile(const char* path) {
  FILE* f = std::fopen(path, "rb"); CHECK(f);
  std::vector<uint8_t> data(8 << 20);
  data.resize(std::fread(data.data(), 1, data.size(), f)); std::fclose(f);
  return data;
}
// 720p recorder slices -> feed -> DAVE -> RTP -> receiver, with a HOME pause.
void game(const char* input, const char* output, const char* spsPath) {
  FILE* f = std::fopen(spsPath, "wb"); CHECK(f);
  std::vector<uint8_t> safe, again;
  const uint8_t recorder[] = {0x67, 0x64, 0x0C, 0x20, 0xAC, 0x2B, 0x40, 0x28, 0x02, 0xDD, 0x35, 0x01, 0x0D, 0x01, 0xE0, 0x80};
  CHECK(Swiscord::receiverSafeSps(recorder, sizeof recorder, safe));
  CHECK(Swiscord::receiverSafeSps(safe.data(), safe.size(), again) && again == safe);
  for (size_t n = 0; n < sizeof recorder - 1; ++n) Swiscord::receiverSafeSps(recorder, n, again);
  std::fwrite(safe.data(), 1, safe.size(), f); std::fclose(f);

  VoiceConnection voice;
  voice.dave->encryptor.AssignSsrcToCodec(1001, Codec::H264);
  voice.dave->encryptor.SetKeyRatchet(std::make_unique<Ratchet>());
  Decryptor decryptor;
  decryptor.TransitionToKeyRatchet(std::make_unique<Ratchet>());
  f = std::fopen(output, "wb"); CHECK(f);
  Swiscord::GameVideoFeed feed;
  uint32_t last = 0, sent = 0;
  uint64_t now = 5000000;
  bool keyExpected = true;
  feed.start([&](const uint8_t* p, size_t n, size_t sps, size_t pps, uint32_t ts) {
    CHECK(!sent || ts > last);
    CHECK(ts <= (now - 5000000) * 9 / 100 + 9000);
    last = ts; ++sent;
    CHECK(!keyExpected || sps); keyExpected = false;
    voice.packets.clear();
    voice.sendVideoFrame(p, n, sps, pps, ts);
    std::vector<uint8_t> received;
    for (const auto& packet : voice.packets) {
      const auto& d = packet.data;
      const bool fragment = (d[0] & 0x1F) == 28;
      if (!fragment || (d[1] & 0x80)) received.insert(received.end(), {0, 0, 0, 1});
      if (fragment && (d[1] & 0x80)) received.push_back((d[0] & 0xE0) | (d[1] & 0x1F));
      received.insert(received.end(), d.begin() + (fragment ? 2 : 0), d.end());
    }
    std::vector<uint8_t> plain(decryptor.GetMaxPlaintextByteSize(Video, received.size()));
    size_t written = 0;
    CHECK(decryptor.Decrypt(Video, MakeArrayView<const uint8_t>(received.data(), received.size()),
          MakeArrayView(plain.data(), plain.size()), &written) == IDecryptor::ResultCode::Success);
    CHECK(written == n && !std::memcmp(plain.data(), p, n));
    std::fwrite(plain.data(), 1, written, f);
  }, now);
  const auto data = readFile(input);
  std::vector<uint8_t> buffer(Swiscord::GameVideoFeed::kHeadroom + data.size());
  uint64_t stamp = 700000000;
  unsigned slices = 0, lost = 0;
  bool resumed = false;
  for (size_t i = 0; i + 4 < data.size();) {
    size_t end = i + 3;
    while (end + 3 < data.size() && std::memcmp(&data[end], "\0\0\1", 3)) ++end;
    if (end + 3 >= data.size()) end = data.size();
    size_t length = end - i;
    if (end < data.size() && !data[end - 1]) --length;  // 4-byte start code of the next NAL
    uint8_t* nal = buffer.data() + Swiscord::GameVideoFeed::kHeadroom;
    std::memcpy(nal, &data[i], length);
    const unsigned type = nal[!std::memcmp(nal, "\0\0\1", 3) ? 3 : 4] & 31;
    if (type == 7 || type == 8 || type == 1 || type == 5) {
      if (type == 1 || type == 5) {
        if (++slices == 40) {  // HOME for 5 s: one still a second, then a key frame
          const uint32_t before = sent;
          for (int ms = 0; ms < 5000; ms += 20) { now += 20000; feed.onIdle(now); }
          CHECK(sent - before == 5 && feed.paused() && feed.pauses() == 1);
          stamp += 1000; keyExpected = true;
        }
        now += 33333; stamp += 33333;
        feed.onIdle(now);
      }
      // The recorder loses one frame: nothing built on it may be sent.
      if (slices == 70 && type == 1) { ++lost; i += length; continue; }
      const uint32_t before = sent;
      if (lost && type == 5) keyExpected = true;
      feed.onSlice(nal, length, stamp, now);
      if (type == 1 && slices > 70 && !resumed) CHECK(sent == before && feed.gaps() == 1);
      if (type == 5 && slices > 70) resumed = true;
    }
    i += length;
  }
  CHECK(slices == 120 && lost == 1 && resumed && !feed.paused() && feed.gaps() == 1);
  CHECK(feed.keys() == 4 && feed.stills() == 5 && feed.skipped() == 21 + 20);  // slices 40-60 (HOME), 71-90 (loss)
  std::fclose(f);
  const uint32_t total = sent;
  feed.stop();
  feed.onIdle(now + 9000000);
  CHECK(sent == total);
  std::printf("720p feed: %u frames, %u keys\n", total, feed.keys());
}
int main(int argc, char** argv) {
  if (argc > 3) { game(argv[1], argv[2], argv[3]); return 0; }
  VoiceConnection voice;
  voice.dave->encryptor.AssignSsrcToCodec(1001, Codec::H264);
  voice.dave->encryptor.SetKeyRatchet(std::make_unique<Ratchet>());
  Decryptor decryptor;
  decryptor.TransitionToKeyRatchet(std::make_unique<Ratchet>());
  uint32_t seed = 1;
  for (int f = 0; f < 60; ++f) {
    const bool noisy = f % 3 == 2;
    struct { std::vector<uint8_t> annexB; size_t spsLen = 0, ppsLen = 0; } frame;
    // A unit as an encoder writes it: 00 00 is never followed by less than 3.
    const auto unit = [&](std::vector<uint8_t> start, size_t size) {
      const size_t before = frame.annexB.size();
      frame.annexB.insert(frame.annexB.end(), {0, 0, 0, 1});
      frame.annexB.insert(frame.annexB.end(), start.begin(), start.end());
      for (int zeros = 0; frame.annexB.size() < before + size;) {
        seed = seed * 1664525u + 1013904223u;
        const uint8_t value = noisy || (seed >> 30) ? seed >> 24 : (seed >> 20) & 3;
        if (zeros >= 2 && value < 4) { frame.annexB.push_back(3); zeros = 0; }
        frame.annexB.push_back(value);
        zeros = value ? 0 : zeros + 1;
      }
      frame.annexB.push_back(0x80);
      return frame.annexB.size() - before - 4;  // without the start code
    };
    if (f % 2 == 0) { frame.spsLen = unit({0x67, 0x42, 0xE0, 0x1F}, 16); frame.ppsLen = unit({0x68, 0xCE}, 9); }
    unit(f % 2 == 0 ? std::vector<uint8_t>{0x65, 0x88, 0x84} : std::vector<uint8_t>{0x41, 0x9A, 0x24}, noisy ? 40000 + f * 137 : 300 + f * 211);
    voice.packets.clear();
    voice.sendVideoFrame(frame.annexB.data(), frame.annexB.size(), frame.spsLen, frame.ppsLen, f * 9000);
    CHECK(!voice.packets.empty() && voice.stats.notEncrypted == 0);
    std::vector<uint8_t> received;  // as a WebRTC H.264 depacketizer rebuilds it
    for (size_t i = 0; i < voice.packets.size(); ++i) {
      const auto& p = voice.packets[i].data;
      CHECK(voice.packets[i].marker == (i + 1 == voice.packets.size()));
      const bool fragment = (p[0] & 0x1F) == 28;
      if (!fragment || (p[1] & 0x80)) received.insert(received.end(), {0, 0, 0, 1});
      if (fragment && (p[1] & 0x80)) received.push_back((p[0] & 0xE0) | (p[1] & 0x1F));
      received.insert(received.end(), p.begin() + (fragment ? 2 : 0), p.end());
    }
    std::vector<uint8_t> plain(decryptor.GetMaxPlaintextByteSize(Video, received.size()));
    size_t written = 0;
    const auto r = decryptor.Decrypt(Video, MakeArrayView<const uint8_t>(received.data(), received.size()),
                                     MakeArrayView(plain.data(), plain.size()), &written);
    if (r != IDecryptor::ResultCode::Success) { std::printf("frame %d: decrypt result %d\n", f, int(r)); return 1; }
    plain.resize(written);
    CHECK(plain == frame.annexB);
  }
  std::puts("DAVE video round trip passed (60 frames)");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-dave-video-") as temp:
    temp = Path(temp)
    cpp = temp / "dave_video_test.cpp"
    cpp.write_text(harness + method("void VoiceConnection::packetizeAndSendNal")
                   + method("void VoiceConnection::sendVideoFrame") + checks)
    includes = [ROOT / "include", DAVE / "includes", DAVE / "src", DAVE / "src/utils", ROOT / "build/third_party/dave/include",
                MLS / "include", MLS / "lib/bytes/include", MLS / "lib/tls_syntax/include"]
    sources = [MLS / "lib/bytes/src/bytes.cpp"]
    sources += [DAVE / "src" / f"{n}.cpp" for n in
                ("encryptor", "decryptor", "cryptor_manager", "frame_processors", "codec_utils", "logger", "version")]
    sources += [p for p in (DAVE / "src/utils").glob("*.cpp") if "leb128" in p.name]
    binary = temp / "dave_video_test"
    subprocess.run(["g++", "-std=c++17", "-O1", "-fsanitize=address,undefined"]
                   + ["-I" + str(i) for i in includes] + [str(cpp), *map(str, sources), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)

    if not shutil.which("ffmpeg"):
        raise SystemExit("ffmpeg is required for the 720p test")
    clip, out, sps = temp / "clip.264", temp / "out.264", temp / "sps.bin"
    subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=s=1280x720:r=30:d=4", "-c:v", "libx264",
                    "-profile:v", "high", "-bf", "0", "-refs", "1", "-g", "30", "-keyint_min", "30", "-sc_threshold", "0",
                    "-threads", "1", "-x264-params", "slices=1:aud=0:nal-hrd=none", "-pix_fmt", "yuv420p", "-b:v", "5M",
                    str(clip)], check=True)
    subprocess.run([str(binary), str(clip), str(out), str(sps)], check=True)
    proc = subprocess.run(["ffmpeg", "-v", "error", "-i", str(out), "-f", "null", "-"], capture_output=True, text=True)
    assert proc.returncode == 0 and not proc.stderr.strip(), proc.stderr[:2000]
    # The patched recorder SPS must describe the same picture, for an independent parser.
    pic = subprocess.run(["ffmpeg", "-v", "trace", "-f", "h264", "-i", "-", "-c", "copy", "-bsf:v", "trace_headers", "-f", "null", "-"],
                         input=b"\0\0\0\1" + sps.read_bytes() + b"\0\0\0\1\x68\xee\x3c\xb0" + b"\0\0\0\1\x65\x88\x84",
                         capture_output=True).stderr.decode(errors="replace")
    fields = dict(re.findall(r"(\w+)\s+[01]+ = (\d+)", pic))
    want = {"profile_idc": "100", "pic_width_in_mbs_minus1": "79", "pic_height_in_map_units_minus1": "44",
            "bitstream_restriction_flag": "1", "max_num_reorder_frames": "0", "max_dec_frame_buffering": "1",
            "max_num_ref_frames": "1", "transfer_characteristics": "13"}
    assert {k: fields.get(k) for k in want} == want, ({k: fields.get(k) for k in want}, pic[-1500:])
    print("720p game video with HOME pause passed")
