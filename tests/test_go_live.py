#!/usr/bin/env python3
"""Production Go Live signalling and state machine against a fake Discord."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SD = ROOT / "third_party/sleepy-discord"
client = (SD / "src/client.cpp").read_text(encoding="utf-8")
header = (SD / "include/sleepy_discord/voice_connection.h").read_text(encoding="utf-8")
swiscord = (ROOT / "core/src/swiscord_client.cpp").read_text(encoding="utf-8")


def block(text, start, end):
    begin = text.index(start)
    return text[begin:text.index(end, begin)]


context = block(header, "\tstruct VoiceContext {", "\tenum AudioSourceType")
protocol = block(client, "\tVoiceContext* BaseDiscordClient::startStream",
                 "\tvoid BaseDiscordClient::leaveVoice")
events = block(client, '\t\t\tcase hash("STREAM_CREATE"', "#endif")
machine = block(swiscord, "class GoLiveEventHandler", "SwiscordClient::~SwiscordClient")

harness = r'''
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstring>
#include <forward_list>
#include <functional>
#include <list>
#include <memory>
#include <string>
#include <vector>
#include <common/ipc_structures.hpp>
#include <common/language.hpp>
#include <swiscord/recorder_loan.hpp>
#include <swiscord/voice_recovery.hpp>
#include <sleepy_discord/json_wrapper.h>
#include <sleepy_discord/snowflake.h>
namespace Logger { void write(const char *, ...) {} }
struct DiscordSession { static void closeIdle() {} };
namespace Utils { time_t now = 1000; time_t current_time_millis() { return now; } }
struct NetworkWatch {
  enum class Event { None, Lost, Back };
  static inline Event next = Event::None;
  bool online() const { return true; }
  Event poll() { const Event e = next; next = Event::None; return e; }
  static int64_t clock() { return Utils::now; }
};
int videos = 0;
struct DiscordUDPClient { static inline std::atomic<uint32_t> dropped{0}, waits{0}; };
using u64 = uint64_t; u64 armGetSystemTick() { return 0; }
struct ProcessorLoad { int busy() { return 0; } static u64 mine() { return 0; } static int part(u64, u64) { return 0; } };
struct SwiscordGameVideo {
  static constexpr int kWidth = 1280, kHeight = 720, kFramerate = 30;
  static SwiscordGameVideo &instance() { static SwiscordGameVideo v; return v; }
  // SysDVR, the other one that wants the recorder.
  static inline int rival_on = 0, rival_leaves_after = 2, rival_stops = 0, rival_starts = 0; static inline bool rival_refuses = false;
  static RecorderLoan::System rival() {
    return {[] { return rival_on > 0; }, [] { if (rival_refuses) return false; ++rival_stops; return true; },
            [] { assert(!attached); rival_on = 1; ++rival_starts; return true; },
            [] { assert(!attached); if (rival_leaves_after && !--rival_leaves_after) rival_on = 0; }};
  }
  static inline bool available = true, video = false, paused = false, attached = false;
  template<class F> bool start(F) { assert(!rival_on); attached = available; videos += attached; return attached; }
  void stop() { videos -= attached; attached = false; }
  void tick() { assert(attached); }
  bool hasVideo() const { return video; }
  bool isPaused() const { return paused; }
  void logStats() {}
  u64 ticks() const { return 0; }
  size_t waiting() const { return 0; }
};
struct SwiscordStreamAudio {
  static SwiscordStreamAudio &instance() { static SwiscordStreamAudio a; return a; }
  static inline bool attached = false, audio = false;
  template<class F> bool start(F) { assert(SwiscordGameVideo::attached); attached = true; return true; }
  void stop() { assert(SwiscordGameVideo::attached); attached = false; }  // before the video, whose clock it uses
  bool hasAudio() const { return audio; }
  void logStats() {}
  u64 ticks() const { return 0; }
};
namespace SleepyDiscord {
struct Server {}; struct Channel {}; struct User {};
class VoiceConnection; class BaseDiscordClient;
struct BaseVoiceEventHandler {
  virtual ~BaseVoiceEventHandler() = default;
  virtual void onReady(VoiceConnection &) {}
  virtual void onClosed(VoiceConnection &, int) {}
  virtual void onCryptoState(VoiceConnection &, unsigned int, bool) {}
  virtual void onStreamSignal(VoiceConnection&, unsigned int, const std::string&) {}
  virtual void onHeartbeatAck(VoiceConnection &, const time_t) {}
};
'''

middle = r'''
class VoiceConnection {
 public:
  BaseDiscordClient *origin; VoiceContext &context; int connection = 0; bool video = false;
  VoiceConnection(BaseDiscordClient *o, VoiceContext &c) : origin(o), context(c) {}
  VoiceContext &getContext() { return context; }
  bool operator==(const VoiceConnection &r) { return this == &r; }
  int width = 0;
  void setVideoEnabled(bool on, int w, int, int = 10) { video = on; width = w; }
  void setVideoPause(unsigned) {}
  void sendVideoFrame(const uint8_t *, size_t, size_t, size_t, uint32_t) {}
  void sendStreamAudio(const uint8_t *, size_t, uint32_t, uint64_t) {}
  void disconnect();
  void processCloseCode(int code);
  struct MediaStats { std::atomic<uint32_t> frames{0}, notEncrypted{0}, packets{0}, receiverReports{0}, nacks{0}, keyframeRequests{0}, transportFeedback{0}, otherPackets{0}, encryptUs{0}, sendUs{0}, lost{0}, requested{0}, resent{0}, unreadable{0}, missing{0}; mutable std::atomic<uint32_t> silenceMs{0}; } stats;
  const MediaStats &getMediaStats() const { return stats; }
  bool watching = false;
  void watchMediaFeedback() { watching = true; }
};
class BaseDiscordClient {
 public:
  bool bot = false, connects = true, limited = false;
  Snowflake<User> userID{std::string("333")};
  std::vector<std::string> sent, urls;
  std::list<VoiceConnection> voiceConnections;
  std::forward_list<VoiceContext> voiceContexts;
  std::forward_list<VoiceContext *> waitingVoiceContexts;
  virtual ~BaseDiscordClient() = default;
  virtual void onStreamUpdate(VoiceContext &, const std::string &, const std::string &) {}
  virtual void onVoiceTeardown() {}
  bool isBot() const { return bot; }
  bool sendL(std::string m) {
    rapidjson::Document d; d.Parse(m.c_str()); assert(!d.HasParseError());
    if (limited) return false;
    sent.push_back(m); return true;
  }
  bool connect(const std::string &url, VoiceConnection *, int &) { urls.push_back(url); return connects; }
  VoiceContext *startStream(Snowflake<Server>, Snowflake<Channel>, const std::string &, BaseVoiceEventHandler *);
  void stopStream(VoiceContext &);
  bool requestCall(Snowflake<Channel>);
  void connectToVoiceIfReady(VoiceContext &);
  void removeVoiceConnectionAndContext(VoiceConnection &);
  void dispatch(const std::string &name, const std::string &body);
};
void VoiceConnection::disconnect() { origin->sendL("{\"op\":19,\"d\":{\"stream_key\":\"" + context.streamKey + "\"}}"); }
void VoiceConnection::processCloseCode(int code) {
  context.getVoiceHandler().onClosed(*this, code);
  origin->removeVoiceConnectionAndContext(*this);
}
namespace json { template<class T> std::string toStdString(const T &v) { return v.GetString(); } }
constexpr unsigned int hash(const char *key, unsigned int i = 0) {
  return !key[i] ? 0 : (hash(key, i + 1) * 31) + key[i] - 'A';
}
'''

dispatch_open = r'''
void BaseDiscordClient::dispatch(const std::string &name, const std::string &body) {
  rapidjson::Document d, t; d.Parse(body.c_str()); t.SetString(name.c_str(), t.GetAllocator());
  switch (hash(name.c_str())) {
'''

nx = r'''
  default: assert(false);
  }
}
}
class GoLiveEventHandler;
class SwiscordClient : public SleepyDiscord::BaseDiscordClient {
 public:
  bool gateway = true;
  int voice_marker = 0; int *_current_voice_connection = &voice_marker;
  struct { SleepyDiscord::Snowflake<SleepyDiscord::Server> serverID{std::string("111")};
           SleepyDiscord::Snowflake<SleepyDiscord::Channel> channelID{std::string("222")};
           std::string sessionID = "sess"; } _current_voice_context;
  enum class Retry { Never, Alone, WithVoice };
  VoiceRecovery _recovery; bool _join_interrupted = false;
  IPCStruct::VoiceStatus _voice_status{};
  void openGoLive();
  bool isConnected() const { return gateway; }
  bool isConnectedVoiceChannel() const { return _current_voice_connection; }
  SleepyDiscord::VoiceContext *_go_live_context = nullptr;
  SleepyDiscord::VoiceConnection *_go_live_connection = nullptr;
  time_t _go_live_logged = 0;
  ProcessorLoad _load; u64 _load_at = 0, _load_video = 0, _load_audio = 0, _load_loop = 0;
  void logGoLiveStats();
  bool _go_live_game = false;
  RecorderLoan _recorder{SwiscordGameVideo::rival()};
  IPCStruct::GoLiveStatus _go_live_status{};
  time_t _go_live_started = 0;
  bool _go_live_stop_pending = false;
  void setGoLiveStatus(IPCStruct::GoLiveState, const char *);
  void failGoLive(const char *, Retry = Retry::Never);
  void startGoLiveVideo(SleepyDiscord::VoiceConnection &);
  void stopGoLiveVideo();
  void stopGoLive();
  void tickGoLive();
  void setGoLive(bool);
  void onStreamUpdate(SleepyDiscord::VoiceContext &, const std::string &, const std::string &) override;
  void onVoiceTeardown() override;
};
'''

checks = r'''
using State = IPCStruct::GoLiveState;
const std::string KEY = "guild:111:222:333";
const std::string CREATE = "{\"stream_key\":\"" + KEY + "\",\"rtc_server_id\":\"9000\"}";
const std::string SERVER = "{\"stream_key\":\"" + KEY + "\",\"endpoint\":\"rtc.example:2096\",\"token\":\"t\"}";
bool clean(SwiscordClient &c) {
  return c.voiceContexts.empty() && c.waitingVoiceContexts.empty() &&
         c.voiceConnections.empty() && !c._go_live_context &&
         !c._go_live_connection && !videos && !SwiscordStreamAudio::attached;
}
bool last(SwiscordClient &c, const char *op) { return c.sent.back().find(op) != std::string::npos; }
void open(SwiscordClient &c, bool server_first = false) {
  c.setGoLive(true);
  assert(c._go_live_status.state == State::Starting);
  c.dispatch(server_first ? "STREAM_SERVER_UPDATE" : "STREAM_CREATE", server_first ? SERVER : CREATE);
  assert(c.voiceConnections.empty());
  c.dispatch(server_first ? "STREAM_CREATE" : "STREAM_SERVER_UPDATE", server_first ? CREATE : SERVER);
}
void ready(SwiscordClient &c) {
  auto &v = c.voiceConnections.front(); auto &h = v.context.getVoiceHandler();
  h.onCryptoState(v, 4, false);
  assert(c._go_live_status.state == State::Accepted && !videos);
  h.onReady(v);
}
int main() {
  for (bool server_first : {false, true}) {
    SwiscordClient c;
    open(c, server_first);
    assert(c.sent[0].find("\"op\":18") != std::string::npos);
    assert(c.sent[1].find("\"op\":22") != std::string::npos && c.sent[1].find(KEY) != std::string::npos);
    assert(c.voiceConnections.size() == 1 && c.waitingVoiceContexts.empty());
    assert(c.urls[0] == "wss://rtc.example:2096/?v=8");
    auto &ctx = c.voiceConnections.front().context;
    assert(ctx.signalingServerID() == "9000" && ctx.daveChannelID() == 8999);
    c.dispatch("STREAM_SERVER_UPDATE", SERVER);  // must not open a second connection
    assert(c.voiceConnections.size() == 1);
    ready(c);
    assert(c._go_live_status.state == State::Live && videos == 1);
    assert(c.voiceConnections.front().video && c.voiceConnections.front().watching);
    Utils::now += 10001; c.tickGoLive(); assert(c._go_live_status.state == State::Live);
    c.setGoLive(true); assert(videos == 1 && c.voiceConnections.size() == 1);
    c.setGoLive(false);
    assert(clean(c) && last(c, "\"op\":19") && c._go_live_status.state == State::Off);
    assert(c.isConnectedVoiceChannel());
    open(c); ready(c); c.onVoiceTeardown(); assert(clean(c));
  }
  { // refused by Discord before a server is assigned
    SwiscordClient c; c.setGoLive(true);
    c.dispatch("STREAM_DELETE", "{\"stream_key\":\"" + KEY + "\",\"reason\":\"unauthorized\"}");
    assert(c._go_live_status.state == State::Failed);
    c.tickGoLive();
    assert(clean(c) && c._go_live_status.state == State::Failed);
    assert(std::string(c._go_live_status.detail).find("permission") != std::string::npos);
    open(c); ready(c); assert(videos == 1); c.setGoLive(false); assert(clean(c));
  }
  { // other streams and incomplete events are ignored
    SwiscordClient c; c.setGoLive(true);
    c.dispatch("STREAM_CREATE", R"({"stream_key":"guild:1:2:3","rtc_server_id":"5"})");
    c.dispatch("STREAM_SERVER_UPDATE", "{\"stream_key\":\"" + KEY + "\",\"endpoint\":null,\"token\":\"t\"}");
    c.dispatch("STREAM_DELETE", "{}");
    assert(c.voiceConnections.empty() && c._go_live_status.state == State::Starting);
    Utils::now += 30001; c.tickGoLive();
    assert(clean(c) && c._go_live_status.state == State::Failed && last(c, "\"op\":19"));
  }
  { // socket closed by Discord, unreachable server, local crypto failure
    SwiscordClient c; open(c); ready(c);
    c.voiceConnections.front().processCloseCode(4014);
    assert(clean(c) && c._go_live_status.close_code == 4014);
    c.tickGoLive(); assert(c._go_live_status.state == State::Failed && c.isConnectedVoiceChannel());
    c.connects = false; open(c); c.tickGoLive();
    assert(clean(c) && c._go_live_status.state == State::Failed);
    c.connects = true; open(c); ready(c);
    auto &v = c.voiceConnections.front(); v.context.getVoiceHandler().onClosed(v, -2);
    assert(!videos && c.voiceConnections.size() == 1);
    c.tickGoLive(); assert(clean(c) && c._go_live_status.state == State::Failed);
  }
  { // bots, no voice, rate limit, no capture
    SwiscordClient c; c.bot = true; c.setGoLive(true);
    assert(c.sent.empty() && c._go_live_status.state == State::Failed);
    c.bot = false; c._current_voice_connection = nullptr; c.setGoLive(true);
    assert(c.sent.empty() && c._go_live_status.state == State::Failed);
    c._current_voice_connection = &c.voice_marker; c.limited = true; c.setGoLive(true);
    assert(clean(c) && c._go_live_status.state == State::Failed);
    c.limited = false; SwiscordGameVideo::available = false; open(c); ready(c);
    assert(c._go_live_status.state == State::Failed && !videos && std::strstr(c._go_live_status.detail, "busy"));
    c.tickGoLive(); assert(clean(c) && c._go_live_status.state == State::Failed); c.setGoLive(false); assert(clean(c));
  }
  { // hardware video of the game, with its pauses; every exit detaches it
    using Game = SwiscordGameVideo;
    Game::available = true;
    SwiscordClient c; open(c); ready(c);
    auto detail = [&](const char *s) { c.tickGoLive(); return std::strstr(c._go_live_status.detail, s) != nullptr; };
    assert(c._go_live_game && videos == 1 && c.voiceConnections.front().width == 1280);
    assert(detail("open a game")); assert(SwiscordStreamAudio::attached); Game::video = true; assert(detail("no sound"));
    SwiscordStreamAudio::audio = true; assert(detail("720p with sound"));
    Game::paused = true; assert(detail("paused")); Game::paused = false; assert(detail("720p"));
    c.setGoLive(false); assert(clean(c) && !c._go_live_game && !Game::attached);
    open(c); ready(c); c.voiceConnections.front().processCloseCode(4014);
    assert(clean(c) && !Game::attached); c.tickGoLive();
    open(c); ready(c); c.onVoiceTeardown(); assert(clean(c) && !Game::attached);
    c._current_voice_connection = &c.voice_marker;
    // SysDVR is on: off before the video, back on once the stream is over.
    Game::rival_on = 1; Game::rival_leaves_after = 3; open(c); ready(c);
    assert(c._go_live_game && Game::rival_stops == 1 && !Game::rival_on && !Game::rival_starts);
    for (int i = 0; i < 50; ++i) c.tickGoLive();
    assert(!Game::rival_starts); c.setGoLive(false); c.tickGoLive(); assert(clean(c) && Game::rival_starts == 1 && Game::rival_on);
    c.tickGoLive(); assert(Game::rival_starts == 1);
    // The stream drops and comes back by itself: SysDVR does not get in between.
    Game::rival_leaves_after = 1; open(c); ready(c); c.failGoLive("x", SwiscordClient::Retry::Alone); c.tickGoLive(); c.tickGoLive();
    assert(c._go_live_status.state == State::Reconnecting && Game::rival_starts == 1); c.setGoLive(false); c.tickGoLive(); assert(Game::rival_starts == 2);
    // It does not leave: no video, and it is told to start again anyway.
    Game::rival_leaves_after = 1000; open(c); ready(c); assert(!c._go_live_game && c._go_live_status.state == State::Failed);
    c.tickGoLive(); c.tickGoLive(); assert(clean(c) && !c._recorder.taken() && Game::rival_on); c.setGoLive(false);
    Game::rival_refuses = true; const int before = Game::rival_starts; open(c); ready(c); c.tickGoLive(); c.tickGoLive(); assert(clean(c) && Game::rival_starts == before); c.setGoLive(false);
    // It was off: it stays off.
    Game::rival_refuses = false; Game::rival_on = 0; open(c); ready(c); c.setGoLive(false); c.tickGoLive(); assert(!Game::rival_on && Game::rival_starts == before);
  }
  { // in a private call there is no server
    SwiscordClient c; c._current_voice_context.serverID = {}; c.setGoLive(true);
    assert(c.sent[0].find(R"("type":"call","guild_id":null,"channel_id":"222")") != std::string::npos);
    c.dispatch("STREAM_CREATE", R"({"stream_key":"call:222:333","rtc_server_id":"9000"})");
    c.dispatch("STREAM_SERVER_UPDATE", R"({"stream_key":"call:222:333","endpoint":"rtc.example:2096","token":"t"})");
    ready(c); assert(c._go_live_status.state == State::Live);
    c.setGoLive(false); assert(clean(c) && last(c, "\"op\":19") && last(c, "call:222:333"));
  }
  puts("Go Live signalling and state machine tests passed");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-golive-") as temp:
    temp = Path(temp)
    cpp = temp / "golive.cpp"
    cpp.write_text(harness + context + middle + protocol + dispatch_open + events + nx + machine + checks,
                   encoding="utf-8")
    binary = temp / "golive"
    subprocess.run([
        "g++", "-std=c++17", "-O1", "-Wno-deprecated-declarations",
        "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
        "-I" + str(ROOT / "include"), "-I" + str(SD / "include"),
        "-I" + str(SD / "include/sleepy_discord"),
        str(cpp), str(ROOT / "common/src/ipc_structures.cpp"), str(ROOT / "common/src/language.cpp"), "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary)], check=True)
