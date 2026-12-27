#!/usr/bin/env python3
"""Exercise the production join/cancel/timeout/status code paths without Discord."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "core/src/swiscord_client.cpp").read_text()
methods = source[source.index("void SwiscordClient::joinVoiceChannel"):
                 source.index("void SwiscordClient::loadSettings(")]
# Notices have a test of their own: tests/test_alerts.py
alerts = methods[methods.index("// ---- notices and sounds"):
                 methods.index("void SwiscordClient::tick() {")]
methods = methods.replace(alerts, "") + source[source.index("void SwiscordClient::tickStart()"):
                                              source.index("void SwiscordClient::setVoiceUserMultiplier(")]
closed = source[source.index("  void onClosed("):
                source.index("  inline void onHeartbeat(")]

harness = r'''
#include <cassert>
#include <map>
#include <memory>
#include <vector>
#include <common/ipc_structures.hpp>
#include <common/language.hpp>
#include <swiscord/voice_recovery.hpp>
#include <sleepy_discord/snowflake.h>
namespace Logger { void write(const char *, ...) {} }
struct DiscordSession { static void closeIdle() {} };
namespace Utils {
  time_t now=100;
  time_t current_time_millis() { return now; }
}
struct NetworkWatch {
  enum class Event { None, Lost, Back };
  static inline Event next = Event::None;
  bool on = true; bool online() const { return on; }
  Event poll() { const Event e = next; next = Event::None; return e; }
  static int64_t clock() { return Utils::now; }
};
namespace SleepyDiscord {
struct Server {};
struct Channel {};
struct VoiceServerUpdate { Snowflake<Server> serverID; Snowflake<Channel> channelID; };
struct VoiceConnection {};
struct BaseVoiceEventHandler {
  virtual ~BaseVoiceEventHandler() = default;
  virtual void onClosed(VoiceConnection &, int) {}
  virtual void onCryptoState(VoiceConnection &, unsigned int, bool) {}
};
struct VoiceContext {
  bool handler_attached=false;
  Snowflake<Server> server;
  Snowflake<Channel> channel;
  template<class T, class Client> void startVoiceHandler(Client &) { handler_attached=true; }
};
}
class DiscordClient { public: void tick() {} };
class VoiceEventHandler;
class SwiscordClient : public DiscordClient {
 public:
  bool gateway_connected=true;
  IPCStruct::VoiceStatus _voice_status{};
  time_t _voice_started=0;
  void setVoiceDetail(const char *text) { IPCStruct::copy_text(_voice_status.detail, sizeof(_voice_status.detail), text); }
  struct LocalVoiceContext {};
  LocalVoiceContext _current_voice_context;
  SleepyDiscord::VoiceConnection *_current_voice_connection=nullptr;
  SleepyDiscord::VoiceContext context;
  std::map<int64_t,std::vector<IPCStruct::DiscordChannel>> _channels;
  int requests=0,cancels=0;
  std::vector<int> voiceConnections;
  bool isConnected() const { return gateway_connected; }
  bool isConnectedVoiceChannel() const { return _current_voice_connection != nullptr; }
  auto &createVoiceContext(SleepyDiscord::Snowflake<SleepyDiscord::Server> server,
                           SleepyDiscord::Snowflake<SleepyDiscord::Channel> channel) {
    context={}; context.server=server; context.channel=channel; return context;
  }
  enum VoiceMode { normal = 0, mute = 1, deafen = 2 };
  bool _self_muted=false,_self_deafened=false;
  int last_mode=0;
  void connectToVoiceChannel(SleepyDiscord::VoiceContext &voice, VoiceMode mode) {
    assert(voice.handler_attached); ++requests; last_mode=mode;
  }
  void disconnectAllVoiceChannels() { ++cancels; voiceConnections.clear(); }
  int live_stops=0, live_fails=0;
  enum class Retry { Never, Alone, WithVoice };
  NetworkWatch _network; VoiceRecovery _recovery;
  IPCStruct::GoLiveStatus _go_live_status{};
  bool _join_interrupted=false,_voice_kicked=false,_voice_moved=false;
  int64_t _voice_closed_at=-1,_voice_server_changed_at=-1;
  void networkRestored() {}
  int64_t _voice_server=0;
  void openGoLive() {}
  void setGoLiveStatus(IPCStruct::GoLiveState, const char *) {}
  void openVoice(int64_t,int64_t);
  void closeVoice();
  void showReconnecting(const IPCStruct::DiscordChannel &);
  void giveUpVoice(const char *);
  void tickRecovery();
  void tickAlerts() {}
  void onEditVoiceServer(SleepyDiscord::VoiceServerUpdate &);
  void stopGoLive() { ++live_stops; }
  void failGoLive(const char *, Retry) { ++live_fails; }
  void tickGoLive() {}
  void tickVolumes() {}
  bool _start_waiting = false; int64_t _start_by = -1; int starts = 0; void tickStart(); void startConnection() { _start_waiting = false; ++starts; }
  struct Settings { void tick(int64_t) {} }; std::unique_ptr<Settings> _settings;
  void joinVoiceChannel(int64_t,int64_t);
  // Private calls have a test of their own: tests/test_private_calls.py
  struct Calls { void quiet(int64_t,int64_t) {} bool has(int64_t) { return true; } } *_calls=nullptr;
  int64_t _dialing=0,_call_asked_until=-1,_calling_until=-1; bool _dial_waiting=false,_call_answered=false;
  SleepyDiscord::Snowflake<int> getID() const { return {}; }
  static SleepyDiscord::Snowflake<SleepyDiscord::Server> serverOf(int64_t id) { return id; }
  static bool isDirect(int64_t id) { return id == -1; }
  IPCStruct::DiscordChannel directChannel(int64_t) { return {}; }
  void updateIncoming() {} void tickCalls() {}
  void disconnectVoiceChannel();
  void tick();
};
class VoiceEventHandler : public SleepyDiscord::BaseVoiceEventHandler {
  SwiscordClient &_client;
 public:
  explicit VoiceEventHandler(SwiscordClient &client) : _client(client) {}
'''

checks = r'''
int main() {
  using State=IPCStruct::VoiceConnectionState;
  // Signed in before: as soon as there is a network, or after a minute anyway.
  { SwiscordClient c; c.gateway_connected=false; for(int i=0;i<50;++i) c.tick(); assert(!c.starts);
    c._start_waiting=true; c._network.on=false; c.tick(); Utils::now+=59000; c.tick(); assert(!c.starts);
    c._network.on=true; c.tick(); c.tick(); assert(c.starts==1);
    SwiscordClient d; d.gateway_connected=false; d._start_waiting=true; d._network.on=false; d.tick(); Utils::now+=60001; d.tick(); d.tick(); assert(d.starts==1); }
  SwiscordClient client;
  client._channels[1].push_back(IPCStruct::create_discord_channel(
      "The selected channel",1,42,IPCStruct::DiscordChannelType::SERVER_VOICE));
  client.joinVoiceChannel(1,42);
  assert(client.requests == 1 && client._voice_status.state == State::Connecting);
  assert(client.context.server.number() == 1 && client.context.channel.number() == 42);
  assert(std::string(client._voice_status.channel.name) == "The selected channel");
  client.joinVoiceChannel(1,42);
  assert(client.requests == 1); // repeated A must not enqueue duplicate sessions.
  client._self_muted=true; // the microphone stays off when changing channel.
  client.joinVoiceChannel(1,43);
  assert(client.last_mode == SwiscordClient::mute);
  client._self_muted=false;
  assert(client.requests == 2 && client._voice_status.channel.id == 43);
  client.disconnectVoiceChannel();
  assert(client._voice_status.state == State::Disconnected && !client.isConnectedVoiceChannel());
  client.joinVoiceChannel(1,42);
  Utils::now+=30001;
  client.tick();
  assert(client._voice_status.state == State::Failed && client._voice_status.channel.id == 42);
  assert(std::strlen(client._voice_status.detail) > 0);
  client.joinVoiceChannel(1,42); // retry after timeout.
  assert(client._voice_status.state == State::Connecting);
  VoiceEventHandler events(client);
  SleepyDiscord::VoiceConnection voice;
  events.onClosed(voice,4017);
  assert(client.live_fails == 1); // the stream cannot outlive the voice session.
  assert(client._voice_status.close_code == 4017 && client._voice_status.state == State::Failed);
  assert(std::string(client._voice_status.detail).find("encryption") != std::string::npos);
  client.voiceConnections.push_back(1);
  client.tick();
  assert(client.voiceConnections.empty() && client._voice_status.close_code == 4017);
  client.gateway_connected=false;
  int requests=client.requests;
  client.joinVoiceChannel(1,42);
  assert(client.requests == requests && client._voice_status.state == State::Failed);
  puts("Voice join/status regression tests passed");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-voice-") as temp:
    temp = Path(temp)
    cpp = temp / "voice.cpp"
    cpp.write_text(harness + closed + "};\n" + methods + checks)
    binary = temp / "voice"
    subprocess.run([
        "g++", "-std=c++17", "-O1", "-Wno-deprecated-declarations",
        "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
        "-I" + str(ROOT / "include"),
        "-I" + str(ROOT / "third_party/sleepy-discord/include"),
        "-I" + str(ROOT / "third_party/sleepy-discord/include/sleepy_discord"),
        str(cpp), str(ROOT / "common/src/ipc_structures.cpp"), str(ROOT / "common/src/language.cpp"), "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary)], check=True)
