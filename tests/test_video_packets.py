#!/usr/bin/env python3
"""Host regression tests for H.264 Constrained Baseline encoder and RFC 6184 RTP video packetization."""
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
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
#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <thread>
#include <vector>
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

// Stand-in cipher with the shape of XChaCha20-Poly1305: same sizes, nonce and
// authenticated data, not its security.
#define crypto_aead_xchacha20poly1305_ietf_ABYTES 16U
typedef unsigned long long ull;
void seal(uint8_t* tag, const uint8_t* c, ull n, const uint8_t* a, ull an, const uint8_t* nonce, const uint8_t* k) {
  uint64_t h = 1469598103934665603ULL;
  auto mix = [&](const uint8_t* p, ull l) { for (ull i = 0; i < l; ++i) h = (h ^ p[i]) * 1099511628211ULL; };
  mix(c, n); mix(a, an); mix(nonce, 24); mix(k, 32);
  std::memcpy(tag, &h, 8); std::memcpy(tag + 8, &h, 8);
}
int crypto_aead_xchacha20poly1305_ietf_encrypt(uint8_t* c, ull* cl, const uint8_t* m, ull n, const uint8_t* a, ull an,
    const uint8_t*, const uint8_t* nonce, const uint8_t* k) {
  for (ull i = 0; i < n; ++i) c[i] = m[i] ^ k[i % 32] ^ nonce[i % 4];
  seal(c + n, c, n, a, an, nonce, k); *cl = n + 16; return 0;
}
int crypto_aead_xchacha20poly1305_ietf_decrypt(uint8_t* m, ull* ml, uint8_t*, const uint8_t* c, ull n, const uint8_t* a, ull an,
    const uint8_t* nonce, const uint8_t* k) {
  uint8_t tag[16];
  if (n < 16) return -1;
  seal(tag, c, n - 16, a, an, nonce, k);
  if (std::memcmp(tag, c + n - 16, 16)) return -1;
  for (ull i = 0; i < n - 16; ++i) m[i] = c[i] ^ k[i % 32] ^ nonce[i % 4];
  *ml = n - 16; return 0;
}

struct VoiceConnection {
  enum State : uint8_t { ABLE = 7 };
  State state = ABLE;
  static constexpr int nonceSize = 24, rtpHeaderLength = 12;
  uint32_t sSRC = 1000, videoSSRC = 1001, rtxSSRC = 1002, encryptNonce = 0, videoOctets = 0;
  uint16_t videoSequence = 65400, transportSequence = 0;  // wraps during the test
  uint8_t secretKey[32];
  struct { bool goLive = true; } context;
  std::mutex rtpSendLock;
  struct MediaStats {
    std::atomic<uint32_t> packets{0}, receiverReports{0}, nacks{0}, keyframeRequests{0}, transportFeedback{0},
      otherPackets{0}, sendUs{0}, lost{0}, requested{0}, resent{0}, unreadable{0}, missing{0};
    mutable std::atomic<uint32_t> silenceMs{0}; int64_t lastArrival = 0;
  } stats, *raw = &stats;
  struct { MediaStats* p; MediaStats* operator->() { return p; } MediaStats* get() { return p; } } mediaStats{&stats};
  struct {
    std::vector<std::vector<uint8_t>> sent;
    size_t largest = 0;
    void send(const uint8_t* p, size_t n) { sent.emplace_back(p, p + n); }
    void sendBatch(const uint8_t* p, const size_t* s, size_t c) {
      largest = std::max(largest, c);
      for (size_t i = 0; i < c; p += s[i++]) send(p, s[i]);
    }
  } UDP;
  struct Clock { time_t now = 5000; time_t getEpochTimeMillisecond() const { return now; } } clock, *origin = &clock;
  struct Dave { bool works = true; bool encrypt(const uint8_t* p, size_t n, std::vector<uint8_t>& o) {
    o.assign(p, p + n); o.push_back(0xFA); return works; } } daveSession, *dave = &daveSession;
  uint16_t sequence = 0; uint32_t timestamp = 0; std::size_t samplesSentLastTime = 0; time_t lastSenderReport = 5000;
  void sendVideoSenderReport(uint32_t, uint32_t);
  void sendSenderReport(uint32_t, uint32_t, uint64_t, uint32_t, uint32_t);
  void sendAudioData(uint8_t*&, const std::size_t&, const std::size_t&);
  void sendStreamAudio(const uint8_t*, std::size_t, uint32_t, uint64_t);
  void sendVideoRtpPacket(const uint8_t*, std::size_t, uint32_t, bool);
  static void readArrivals(MediaStats&, const uint8_t*, std::size_t);
MEMBERS
};
'''
checks = r'''
struct Rtp {
  bool marker; unsigned type; uint16_t sequence, transport; uint32_t stamp, ssrc;
  std::map<int, std::vector<uint8_t>> ext; std::vector<uint8_t> payload;
};
Rtp receive(VoiceConnection& v, const std::vector<uint8_t>& p) {
  CHECK(p.size() > 36 && p.size() <= 1400 && p[0] == 0x90);
  auto u = [&](size_t i, int n) { uint32_t x = 0; while (n--) x = x << 8 | p[i++]; return x; };
  Rtp r{bool(p[1] & 0x80), p[1] & 0x7Fu, uint16_t(u(2, 2)), 0, u(4, 4), u(8, 4), {}, {}};
  CHECK(u(12, 2) == 0xBEDE);
  const size_t words = u(14, 2) * 4;
  uint8_t nonce[24] = {};
  std::memcpy(nonce, p.data() + p.size() - 4, 4);
  std::vector<uint8_t> plain(p.size());
  ull n = 0;
  CHECK(!crypto_aead_xchacha20poly1305_ietf_decrypt(plain.data(), &n, nullptr, p.data() + 16, p.size() - 20, p.data(), 16, nonce, v.secretKey));
  for (size_t i = 0; i < words;) {
    if (!plain[i]) { ++i; continue; }
    const size_t size = (plain[i] & 15) + 1;
    CHECK(i + 1 + size <= words);
    r.ext[plain[i] >> 4].assign(plain.begin() + i + 1, plain.begin() + i + 1 + size);
    i += 1 + size;
  }
  r.payload.assign(plain.begin() + words, plain.begin() + n);
  CHECK(r.ext.size() == 3 && r.ext[5].size() == 2);
  r.transport = uint16_t(r.ext[5][0] << 8 | r.ext[5][1]);
  // 500 ms to 1.5 s: a zero minimum disables smoothing at the viewer.
  CHECK(r.ext[6] == (std::vector<uint8_t>{0x03, 0x20, 0x96}));
  CHECK(r.ext[r.type == 102 ? 12 : 11] == (std::vector<uint8_t>{'1', '0', '0'}));
  return r;
}
std::vector<uint8_t> rtcp(VoiceConnection& v, std::vector<uint8_t> plain) {
  static uint8_t counter = 0;
  uint8_t nonce[24] = {9, 9, 9, ++counter};
  std::vector<uint8_t> out(plain.begin(), plain.begin() + 8);
  out.resize(plain.size() + 16);
  ull n;
  crypto_aead_xchacha20poly1305_ietf_encrypt(out.data() + 8, &n, plain.data() + 8, plain.size() - 8, plain.data(), 8, nullptr, nonce, v.secretKey);
  out.insert(out.end(), nonce, nonce + 4);
  return out;
}
std::vector<uint8_t> nack(uint16_t first, uint16_t mask, uint8_t ssrcLow = 0xE9) {
  return {0x81, 205, 0, 3, 0, 0, 0, 1, 0, 0, 3, ssrcLow, uint8_t(first >> 8), uint8_t(first), uint8_t(mask >> 8), uint8_t(mask)};
}
int main() {
  VoiceConnection v;
  for (int i = 0; i < 32; ++i) v.secretKey[i] = uint8_t(i * 37 + 1);
  auto content = [](int i) {
    std::vector<uint8_t> p(i % 5 ? 1150 : 40);
    for (size_t b = 0; b < p.size(); ++b) p[b] = uint8_t(i * 7 + b);
    return p;
  };
  // Three hundred packets, 30 a frame, across the sequence wrap.
  for (int i = 0; i < 300; ++i) { const auto p = content(i); v.sendVideoRtpPacket(p.data(), p.size(), i / 30 * 3000, i % 30 == 29); }
  CHECK(v.UDP.sent.size() == 300 && v.UDP.largest == 12 && v.stats.packets == 300);
  for (int i = 0; i < 300; ++i) {
    const Rtp r = receive(v, v.UDP.sent[i]);
    CHECK(r.type == 101 && r.ssrc == 1001 && r.sequence == uint16_t(65401 + i) && r.transport == i + 1);
    CHECK(r.stamp == uint32_t(i / 30 * 3000) && r.marker == (i % 30 == 29) && r.payload == content(i));
  }

  // The server misses 65534 and, through the bitmask, 65535 and 2 (after the wrap).
  auto message = nack(65534, 1 << 0 | 1 << 3);
  v.UDP.sent.clear();
  v.handleMediaFeedback(rtcp(v, message));
  CHECK(v.stats.nacks == 1 && v.stats.requested == 3 && v.stats.resent == 3 && v.UDP.sent.size() == 3);
  const uint16_t lost[] = {65534, 65535, 2};
  for (int k = 0; k < 3; ++k) {
    const Rtp r = receive(v, v.UDP.sent[k]);
    const int i = uint16_t(lost[k] - 65401);
    CHECK(r.type == 102 && r.ssrc == 1002 && r.sequence == k + 1 && r.transport == 301 + k);
    CHECK(r.stamp == uint32_t(i / 30 * 3000) && r.marker == (i % 30 == 29));
    CHECK(r.payload[0] == lost[k] >> 8 && r.payload[1] == (lost[k] & 255));
    CHECK(std::vector<uint8_t>(r.payload.begin() + 2, r.payload.end()) == content(i));
  }
  v.handleMediaFeedback(rtcp(v, message));  // repeated at once: ignored
  CHECK(v.stats.requested == 6 && v.stats.resent == 3);
  std::this_thread::sleep_for(std::chrono::milliseconds(60));
  v.handleMediaFeedback(rtcp(v, message));  // still missing after a while
  CHECK(v.stats.resent == 6);

  // Never sent, too old, or another stream.
  v.handleMediaFeedback(rtcp(v, nack(20000, 0)));
  v.handleMediaFeedback(rtcp(v, nack(65401 - 1, 0)));
  v.handleMediaFeedback(rtcp(v, nack(100, 0, 0xEA)));
  CHECK(v.stats.resent == 6 && v.stats.nacks == 6 && v.stats.requested == 11);

  // A receiver report joined with a NACK.
  std::vector<uint8_t> both = {0x81, 201, 0, 7, 0, 0, 0, 1, 0, 0, 3, 0xE9, 25, 0, 1, 2};
  both.resize(32);
  const auto more = nack(100, 0);
  both.insert(both.end(), more.begin(), more.end());
  v.handleMediaFeedback(rtcp(v, both));
  CHECK(v.stats.receiverReports == 1 && v.stats.lost == 258 && v.stats.nacks == 7 && v.stats.resent == 7);

  // Damaged or hostile input: counted from the clear header, never acted on.
  auto bad = rtcp(v, message);
  bad[12] ^= 1;
  v.handleMediaFeedback(bad);
  CHECK(v.stats.unreadable == 1 && v.stats.resent == 7);
  for (size_t n = 0; n < bad.size(); ++n) v.handleMediaFeedback({bad.begin(), bad.begin() + n});
  for (size_t n = 8; n < both.size(); ++n) v.handleMediaFeedback(rtcp(v, {both.begin(), both.begin() + n}));
  both[2] = both[3] = 255;
  v.handleMediaFeedback(rtcp(v, both));
  both[2] = both[3] = 0;
  v.handleMediaFeedback(rtcp(v, both));

  // When the packets reached the server. reference is in units of 64 ms.
  const auto arrivals = [](uint32_t reference, uint16_t count, const std::vector<uint8_t>& rest) {
    std::vector<uint8_t> p = {0x8F, 205, 0, 0, 0, 0, 0, 1, 0, 0, 3, 0xE9, 0, 1, uint8_t(count >> 8), uint8_t(count),
      uint8_t(reference >> 16), uint8_t(reference >> 8), uint8_t(reference), 0};
    p.insert(p.end(), rest.begin(), rest.end());
    while (p.size() % 4) p.push_back(0);
    p[3] = uint8_t(p.size() / 4 - 1);
    return p;
  };
  const uint32_t seen = v.stats.transportFeedback;
  // A run of three, 1 ms, 10 ms and 40 ms after one another.
  v.handleMediaFeedback(rtcp(v, arrivals(1000, 3, {0x20, 3, 4, 40, 160})));
  CHECK(v.stats.transportFeedback == seen + 1 && v.stats.silenceMs == 40 && v.stats.missing == 0);
  // One bit each: here, missing, here. 128 ms later: 128 - 51 + 2 = 79, then 5.
  v.handleMediaFeedback(rtcp(v, arrivals(1002, 3, {0xA8, 0, 8, 20})));
  CHECK(v.stats.silenceMs == 79 && v.stats.missing == 1 && v.stats.silenceMs.exchange(0) == 79);
  // Two bits each: a long one, then one that arrived before it.
  v.handleMediaFeedback(rtcp(v, arrivals(1002, 2, {0xE8, 0, 0x03, 0xE8, 0xFF, 0x00})));
  CHECK(v.stats.silenceMs == 243 && v.stats.lastArrival == 1002 * 256 + 1000);
  // Damaged: nothing is read beyond the end, and it always ends.
  for (int i = 0; i < 3000; ++i) {
    std::vector<uint8_t> noise(4 + i % 40);
    for (auto& byte : noise) byte = uint8_t(std::rand());
    auto packet = arrivals(uint32_t(std::rand()), uint16_t(std::rand()), noise);
    packet.resize(8 + std::rand() % (packet.size() - 7));
    const auto exact = std::make_unique<uint8_t[]>(packet.size());
    std::copy(packet.begin(), packet.end(), exact.get());
    VoiceConnection::readArrivals(v.stats, exact.get(), packet.size());
  }

  // Audio of the stream, and sender reports that give both one clock.
  auto open = [&](const std::vector<uint8_t>& p, size_t clear) {
    uint8_t nonce[24] = {};
    std::memcpy(nonce, p.data() + p.size() - 4, 4);
    std::vector<uint8_t> plain(p.begin(), p.begin() + clear);
    plain.resize(p.size() - 20);
    ull n = 0;
    CHECK(!crypto_aead_xchacha20poly1305_ietf_decrypt(plain.data() + clear, &n, nullptr, p.data() + clear, p.size() - clear - 4, p.data(), clear, nonce, v.secretKey));
    return plain;
  };
  auto u32 = [](const std::vector<uint8_t>& p, size_t i) { return uint32_t(p[i]) << 24 | p[i + 1] << 16 | p[i + 2] << 8 | p[i + 3]; };
  auto seconds = [&](const std::vector<uint8_t>& p) { return u32(p, 8) + u32(p, 12) / 4294967296.0; };
  const std::vector<uint8_t> opus(300, 0x5A), picture(900, 0x41);
  v.UDP.sent.clear();
  v.clock.now += 5000;
  v.sendVideoRtpPacket(picture.data(), picture.size(), 90000 * 7, true);          // media time 7 s
  v.sendStreamAudio(opus.data(), opus.size(), 48000 * 7 + 960, 7030000);          // media time 7.03 s
  v.sendStreamAudio(opus.data(), opus.size(), 48000 * 7 + 1920, 7050000);
  CHECK(v.UDP.sent.size() == 5);  // video, report, audio, report, audio
  const auto a = open(v.UDP.sent[2], 12), b = open(v.UDP.sent[4], 12);
  CHECK(a[0] == 0x80 && a[1] == 0x78 && u32(a, 8) == 1000 && u32(a, 4) == 48000 * 7 + 960 && a.size() == 12 + 301);
  CHECK(std::equal(opus.begin(), opus.end(), a.begin() + 12) && u32(b, 4) == 48000 * 7 + 1920 && b[3] == a[3] + 1);
  const auto videoReport = open(v.UDP.sent[1], 8), audioReport = open(v.UDP.sent[3], 8);
  CHECK(videoReport.size() == 28 && videoReport[1] == 200 && u32(videoReport, 4) == 1001 && u32(videoReport, 16) == 90000 * 7);
  CHECK(audioReport[1] == 200 && u32(audioReport, 4) == 1000 && u32(audioReport, 16) == 48000 * 7 + 960);
  CHECK(u32(audioReport, 20) == 1 && u32(audioReport, 24) == 301);
  const double apart = seconds(audioReport) - seconds(videoReport);
  CHECK(apart > 0.0299 && apart < 0.0301);
  v.daveSession.works = false;  // never in clear
  v.sendStreamAudio(opus.data(), opus.size(), 1, 1);
  v.context.goLive = false;
  v.daveSession.works = true;
  v.sendStreamAudio(opus.data(), opus.size(), 1, 1);
  CHECK(v.UDP.sent.size() == 5);
  puts("Video packets, retransmission and stream audio tests passed");
}
'''
source_header = (ROOT / "third_party/sleepy-discord/include/sleepy_discord/voice_connection.h").read_text(encoding="utf-8")
begin = source_header.index("\t\tstatic constexpr std::size_t videoGroup")
members = source_header[begin:source_header.index("\t\tstd::string pendingProtocol;", begin)]
with tempfile.TemporaryDirectory(prefix="swiscord-video-packets-") as temp:
    cpp = Path(temp) / "packets.cpp"
    cpp.write_text(harness.replace("MEMBERS", members)
        + "".join(method(m) for m in (
            "std::size_t VoiceConnection::buildVideoPacket", "void VoiceConnection::sendVideoRtpPacket",
            "void VoiceConnection::resendVideoPacket", "void VoiceConnection::flushVideoBatch",
            "void VoiceConnection::readArrivals", "void VoiceConnection::handleMediaFeedback", "void VoiceConnection::sendVideoSenderReport",
            "void VoiceConnection::sendSenderReport", "void VoiceConnection::sendAudioData",
            "void VoiceConnection::sendStreamAudio"))
        + checks)
    binary = Path(temp) / "packets"
    subprocess.run(["g++", "-std=c++17", "-O1", "-Wall", "-pthread", "-fsanitize=address,undefined",
                    str(cpp), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
