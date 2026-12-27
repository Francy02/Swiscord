#!/usr/bin/env python3
"""Network drops, standby and kicks against the production voice/Go Live code."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SD = ROOT / "third_party/sleepy-discord"
golive = (ROOT / "tests/test_go_live.py").read_text(encoding="utf-8")
client = (SD / "src/client.cpp").read_text(encoding="utf-8")
header = (SD / "include/sleepy_discord/voice_connection.h").read_text(encoding="utf-8")
swiscord = (ROOT / "core/src/swiscord_client.cpp").read_text(encoding="utf-8")


def block(text, start, end):
    begin = text.index(start)
    return text[begin:text.index(end, begin)]


# The fakes of the Go Live test: recorder, audio, voice connection.
fakes = block(golive, "harness = r'''", "'''\n\nmiddle").split("'''", 1)[1]
middle = block(golive, "middle = r'''", "'''\n\ndispatch_open").split("'''", 1)[1]
context = block(header, "\tstruct VoiceContext {", "\tenum AudioSourceType")
protocol = block(client, "\tVoiceContext* BaseDiscordClient::startStream",
                 "\tvoid BaseDiscordClient::leaveVoice")
close_all = block(client, "\tvoid BaseDiscordClient::leaveVoice", "#endif")
events = block(swiscord, "class VoiceEventHandler", "void SwiscordClient::onServer(")
moved = block(swiscord, "void SwiscordClient::onEditVoiceState", "\n  uint32_t flags = 0;") + "}\n"
voice = block(swiscord, "void SwiscordClient::joinVoiceChannel",
              "void SwiscordClient::loadSettings(")
# Notices have a test of their own, here we only listen to the call.
alerts = block(voice, "// ---- notices and sounds", "void SwiscordClient::tick() {")
voice = voice.replace(alerts, "") + "void SwiscordClient::tickStart() {}\n"
calls = (ROOT / "core/src/swiscord_calls.cpp").read_text(encoding="utf-8")
calls = calls[calls.index("SleepyDiscord::Snowflake"):]


def swap(text, old, new):
    assert text.count(old) == 1, old
    return text.replace(old, new)


fakes = swap(fakes, "struct Server {}; struct Channel {}; struct User {};",
             "struct Server {}; struct Channel {}; struct User {};\n"
             "struct VoiceServerUpdate { Snowflake<Server> serverID; Snowflake<Channel> channelID; };\n"
             "struct VoiceState { Snowflake<User> userID; Snowflake<Channel> channelID; };\n"
             "struct BaseAudioOutput { virtual ~BaseAudioOutput() = default; };\n"
             "enum { OK = 200 };")
fakes = swap(fakes, "  virtual void onHeartbeatAck(VoiceConnection &, const time_t) {}",
             "  virtual void onHeartbeat(VoiceConnection &) {}\n"
             "  virtual void onHeartbeatAck(VoiceConnection &, const time_t) {}")
middle = swap(middle, "  void disconnect();\n",
              "  void disconnect();\n"
              "  void setAudioOutput(BaseAudioOutput *o) { delete o; }\n"
              "  template<class T, class C> void startSpeaking(C &) {}\n"
              "  void startListening() {}\n  bool isVideoEnabled() const { return video; }\n")
middle = swap(middle, "  bool isBot() const", '''  bool up = true, member = false, answer = false, quiting = false; int restored = 0;
  bool isQuiting() const { return quiting; }
  Snowflake<User> getID() const { return userID; }
  struct Me { std::string username = "me", globalName, avatar; } me;
  const Me &getSelf() const { return me; }
  void networkRestored() { ++restored; }
  void disconnectAllVoiceChannels();
  void leaveVoice(Snowflake<Server>);
  VoiceContext &createVoiceContext(Snowflake<Server> s, Snowflake<Channel> c) {
    voiceContexts.push_front({s, c, nullptr}); return voiceContexts.front(); }
  enum VoiceMode { normal = 0, mute = 1, deafen = 2 };
  void connectToVoiceChannel(VoiceContext &v, VoiceMode) {
    waitingVoiceContexts.push_front(&v);
    answer = !member; member = member || up;  // no change, no answer
    sendL("{\\"op\\":4,\\"d\\":{\\"channel_id\\":\\"" + v.channelID.string() + "\\"}}"); }
  struct Reply { int statusCode = 500; std::string text; };
  Reply getServers() { return {}; }
  bool isBot() const''')
middle = swap(middle, "    if (limited) return false;", "    if (limited || !up) return false;\n"
              "    if (m.find(\"\\\"op\\\":4\") != std::string::npos && m.find(\"\\\"channel_id\\\":null\") != std::string::npos) member = false;")
middle = swap(middle, 'void VoiceConnection::disconnect() { origin',
              'void VoiceConnection::disconnect() { if (!context.goLive) { if (origin->up) origin->member = false; } else origin')

nx = r'''
#include <swiscord/voice_directory.hpp>
#include <swiscord/chat_feed.hpp>
#include <swiscord/alerts.hpp>
#include <swiscord/private_calls.hpp>
class AudioReceiver : public SleepyDiscord::BaseAudioOutput {
 public: explicit AudioReceiver(SwiscordClient &) {} };
class AudioSender {};
namespace DiscordLists { template<class T> bool parse(const std::string &, T &, size_t) { return false; } template<class T, class O> void sort_servers(T &, const O &) {} }
class DiscordClient : public SleepyDiscord::BaseDiscordClient { public: void tick() {} };
class SwiscordClient : public DiscordClient {
 public:
  struct LocalVoiceContext {
    SleepyDiscord::Snowflake<SleepyDiscord::Server> serverID;
    SleepyDiscord::Snowflake<SleepyDiscord::Channel> channelID;
    std::string sessionID;
    LocalVoiceContext() = default;
    explicit LocalVoiceContext(const SleepyDiscord::VoiceContext &c)
        : serverID(c.getServerID()), channelID(c.getChannelID()), sessionID("sess") {}
  };
  enum class Retry { Never, Alone, WithVoice };
  bool _ready = true;
  LocalVoiceContext _current_voice_context;
  SleepyDiscord::VoiceConnection *_current_voice_connection = nullptr;
  std::vector<IPCStruct::DiscordServer> _servers; std::vector<int64_t> _server_order;
  std::map<int64_t, std::vector<IPCStruct::DiscordChannel>> _channels;
  VoiceDirectory _voice_members;
  std::map<int64_t, uint64_t> _permissions;
  int64_t _direct_until = -1;
  ChatService *_chat = nullptr;
  std::shared_ptr<int> _sound_player;
  Alerts::CallCues _call_cues; std::string heard;
  void cue(Sound s) { heard += std::string(sound_name(s)) + ";"; }
  PrivateCalls *_calls = nullptr; People _people; std::vector<IPCStruct::DiscordChannel> _direct;
  int64_t _direct_asked = -1, _dialing = 0, _call_asked_until = -1, _ring_until = -1, _ring_next = -1, _calling_next = -1, _tell_next = -1, _calling_until = -1;
  static constexpr int ring_every = 2400;
  bool _dial_waiting = false, _call_answered = false;
  IPCStruct::IncomingCall _incoming{};
  struct LateNotice { int64_t at = -1; Alerts::Mention mention; } _late;
  static SleepyDiscord::Snowflake<SleepyDiscord::Server> serverOf(int64_t);
  static bool isDirect(int64_t id) { return id == IPCStruct::direct_messages; }
  void onCallEvent(const std::string &); void endCall(int64_t); void updateIncoming(); void knowPeople();
  bool open = false; bool onScreen() const { return open; }
  int64_t ownVoice() const; void tellCall(); void hushCall();
  struct Notices { int over = 0; void callOver() { ++over; } } notices, *_notices = &notices;
  IPCStruct::DiscordUser person(int64_t) const; IPCStruct::DiscordChannel directChannel(int64_t) const;
  void tickCalls(); void callPrivateChat(int64_t); void declineCall(int64_t); void lookForCall(int64_t);
  int lists = 0; std::vector<IPCStruct::DiscordChannel> friends; std::string told;
  std::vector<IPCStruct::DiscordChannel> &getDirectChannels() {
    _direct_asked = Utils::now; ++lists; _direct = friends;
    for (const auto &f : friends) if (f.userId) _people[f.userId] = IPCStruct::create_discord_user(f.userId, f.name, "");
    return _direct; }
  void notice(Sound s, const std::string &title, const std::string &text, int, int64_t, const std::string &) { told += title + ": " + text + ";"; if (s != Sound::Ring) cue(s); }
  void showMention(const Alerts::Mention &m) { told += m.author + " missed;"; }
  std::string authorization() const { return "key"; }
  void tickAlerts() { _call_cues.update(_voice_status, _go_live_status, [this](Sound s) { cue(s); }); }
  bool _self_muted = false, _self_deafened = false;
  NetworkWatch _network; VoiceRecovery _recovery;
  bool _join_interrupted = false, _voice_kicked = false, _voice_moved = false;
  int64_t _voice_server = 0, _voice_closed_at = -1, _voice_server_changed_at = -1;
  IPCStruct::VoiceStatus _voice_status{}; time_t _voice_started = 0;
  SleepyDiscord::VoiceContext *_go_live_context = nullptr;
  SleepyDiscord::VoiceConnection *_go_live_connection = nullptr;
  time_t _go_live_logged = 0, _go_live_started = 0;
  ProcessorLoad _load; u64 _load_at = 0, _load_video = 0, _load_audio = 0, _load_loop = 0;
  void setVoiceDetail(const char *text) { IPCStruct::copy_text(_voice_status.detail, sizeof(_voice_status.detail), text); }
  bool _go_live_game = false, _go_live_stop_pending = false;
  IPCStruct::GoLiveStatus _go_live_status{};
  RecorderLoan _recorder{SwiscordGameVideo::rival()};
  bool _start_waiting = false; void startConnection() {} int64_t _start_by = -1; void tickStart();
  struct Settings { void tick(int64_t) {} }; std::unique_ptr<Settings> _settings;
  ~SwiscordClient() override;
  bool isConnected() const { return _ready && up; }
  bool isConnectedVoiceChannel() const { return _current_voice_connection; }
  void onReady(); void onServerOrder(const std::vector<std::string> &); void onResumed(); void onDisconnect();
  void joinVoiceChannel(int64_t, int64_t); void disconnectVoiceChannel();
  void openVoice(int64_t, int64_t); void closeVoice();
  void showReconnecting(const IPCStruct::DiscordChannel &);
  void giveUpVoice(const char *); void tickRecovery(); void tick(); void tickVolumes() {}
  void onEditVoiceServer(SleepyDiscord::VoiceServerUpdate &);
  void onEditVoiceState(const SleepyDiscord::VoiceState &);
  void logGoLiveStats(); void setGoLiveStatus(IPCStruct::GoLiveState, const char *);
  void failGoLive(const char *, Retry = Retry::Never); void openGoLive();
  void startGoLiveVideo(SleepyDiscord::VoiceConnection &);
  void stopGoLiveVideo(); void stopGoLive(); void tickGoLive(); void setGoLive(bool);
  void onStreamUpdate(SleepyDiscord::VoiceContext &, const std::string &, const std::string &) override;
  void onVoiceTeardown() override;
};
'''

checks = r'''
using Voice = IPCStruct::VoiceConnectionState;
using Live = IPCStruct::GoLiveState;
struct World {
  SwiscordClient c;
  bool voice_server = true, stream_server = true;
  int count(const char *op) {
    int n = 0;
    for (auto &m : c.sent) n += m.find(op) != std::string::npos;
    return n;
  }
  int joins() { return count("\"op\":4,\"d\":{\"channel_id\""); }
  int streams() { return count("\"op\":18"); }
  void step() {  // one second
    Utils::now += 1000;
    c.tick();
    if (!c.up) return;
    std::vector<SleepyDiscord::VoiceContext *> waiting(c.waitingVoiceContexts.begin(), c.waitingVoiceContexts.end());
    for (auto *w : waiting) {
      if (w->goLive ? !stream_server : !voice_server || !c.answer) continue;
      c.voiceConnections.emplace_front(&c, *w);
      c.waitingVoiceContexts.remove(w);
      auto &v = c.voiceConnections.front();
      w->getVoiceHandler().onCryptoState(v, 4, false);
      w->getVoiceHandler().onReady(v);
    }
  }
  void run(int seconds) { while (seconds-- > 0) step(); }
  SleepyDiscord::VoiceConnection *find(bool live) {
    for (auto &v : c.voiceConnections) if (v.context.goLive == live) return &v;
    return nullptr;
  }
  void close(bool live, int code) { auto *v = find(live); assert(v); v->processCloseCode(code); }
  void gateway(bool on, bool resumed = true) {
    c.up = on;
    if (on && !resumed) c.member = false;
    if (!on) c.onDisconnect(); else if (resumed) c.onResumed(); else c.onReady();
  }
  void drop() {  // every socket dies, the stream first; Discord hears nothing
    c.up = false;
    if (find(true)) close(true, 1006);
    if (find(false)) close(false, 1006);
    gateway(false);
  }
  bool live() { return c._go_live_status.state == Live::Live && find(true) && videos == 1; }
  bool talking() { return c._voice_status.state == Voice::Connected && find(false); }
  bool quiet() { return c.voiceContexts.empty() && c.voiceConnections.empty() && c.waitingVoiceContexts.empty() && !videos; }
  bool says(const char *t) { return std::strstr(c._voice_status.detail, t); }
  World(bool with_live = true) {
    SwiscordGameVideo::available = true;
    c.joinVoiceChannel(1, 42); run(70); assert(talking() && joins() == 1);
    assert(c.heard == "join;");
    if (with_live) { c.setGoLive(true); run(70); assert(live() && streams() == 1 && c.heard == "join;stream_on;"); }
    c.heard.clear();
  }
};
int main() {
  for (bool resumed : {true, false}) {  // short drop, same or new Discord session
    World w; w.drop(); w.run(20);
    assert(w.c._voice_status.state == Voice::Reconnecting && w.c._go_live_status.state == Live::Reconnecting);
    assert(w.quiet() && w.c._voice_status.channel.id == 42 && w.joins() == 1);
    w.gateway(true, resumed); w.run(12);
    assert(w.talking() && w.live() && w.joins() == 2 && w.streams() == 2);
    assert(w.c.heard == "leave;join;stream_on;");
    w.run(600); assert(w.live() && w.joins() == 2 && w.streams() == 2);
    w.c.setGoLive(false); assert(w.c._go_live_status.state == Live::Off);
  }
  for (int minutes : {2, 9, 11, 600}) {  // standby: the dead sockets are found on waking
    World w; Utils::now += minutes * 60000LL; w.c.tick(); w.drop(); w.run(5);
    w.gateway(true, false); w.run(15);
    if (minutes < 10) { assert(w.talking() && w.live()); continue; }
    assert(w.quiet() && w.c._voice_status.state == Voice::Failed && w.says("too long"));
    assert(w.c._go_live_status.state == Live::Off && w.joins() == 1 && w.streams() == 1);
    w.c.joinVoiceChannel(1, 42); w.run(3); assert(w.talking());
    w.run(60); assert(w.streams() == 1);  // the stream waits for the user
  }
  { // Wi-Fi away for longer than the limit, without standby
    World w; w.drop(); w.run(590); assert(w.c._voice_status.state == Voice::Reconnecting);
    w.run(20); assert(w.c._voice_status.state == Voice::Failed && w.says("too long"));
    w.gateway(true, false); w.run(60); assert(w.joins() == 1 && w.quiet());
  }
  { // only the Gateway drops: nobody hears a gap
    World w; auto *v = w.find(false), *s = w.find(true);
    w.gateway(false); w.run(8); w.gateway(true); w.run(60);
    assert(w.talking() && w.live() && w.find(false) == v && w.find(true) == s && w.joins() == 1);
    w.gateway(false); w.run(3); w.gateway(true, false);  // new session: both start again
    assert(w.c._voice_status.state == Voice::Reconnecting); w.run(12);
    assert(w.talking() && w.live() && w.joins() == 2 && w.streams() == 2);
  }
  { // kicked: stay out
    World w; w.close(false, 4014); w.run(120);
    assert(w.quiet() && w.joins() == 1 && w.streams() == 1 && w.says("disconnected"));
    assert(w.c._voice_status.state == Voice::Failed && w.c._go_live_status.state == Live::Failed);
  }
  for (bool other_channel : {false, true}) { // same code: server moved, or user moved
    World w; SleepyDiscord::VoiceServerUpdate u{std::string("1")};
    if (other_channel) w.c.onEditVoiceState({w.c.userID, std::string("43")});
    w.c.onEditVoiceServer(u); w.close(false, 4014); w.run(15);
    if (other_channel) assert(w.quiet() && w.joins() == 1);
    else assert(w.talking() && w.live() && w.joins() == 2);
  }
  { // an old server change does not excuse a kick
    World w; SleepyDiscord::VoiceServerUpdate u{std::string("1")};
    w.c.onEditVoiceServer(u); w.run(60); w.close(false, 4014); w.run(60);
    assert(w.quiet() && w.joins() == 1);
  }
  { // the user changes their mind while it reconnects
    World w; w.drop(); w.run(5); w.c.disconnectVoiceChannel();
    assert(w.c._voice_status.state == Voice::Disconnected && w.c._go_live_status.state == Live::Off);
    w.gateway(true, false); w.run(120); assert(w.quiet() && w.joins() == 1);
    World z; z.drop(); z.run(5); z.c.disconnectVoiceChannel(); z.gateway(true); z.run(60);
    assert(z.quiet() && z.joins() == 1 && !z.c.member);  // not left behind in the channel
    World x; x.drop(); x.run(5); x.c.setGoLive(false); x.gateway(true); x.run(60);
    assert(x.talking() && x.streams() == 1 && x.c._go_live_status.state == Live::Off);
    World y; y.drop(); y.run(5); y.c.onVoiceTeardown(); y.gateway(true, false); y.run(60);
    assert(y.quiet() && y.joins() == 1 && y.c._voice_status.state == Voice::Disconnected);
  }
  { // only the stream drops; then its server never answers
    World w; auto *v = w.find(false);
    w.close(true, 1006); w.run(8); assert(w.live() && w.find(false) == v && w.streams() == 2);
    w.run(70); w.stream_server = false; w.close(true, 4015); w.run(400);
    assert(w.streams() == 2 + VoiceRecovery::kLiveAttempts && w.talking() && !w.find(true));
    assert(w.c._go_live_status.state == Live::Failed);
    w.stream_server = true; w.c.setGoLive(true); w.run(3); assert(w.live());
    w.close(true, 4014); w.run(60); assert(w.c._go_live_status.state == Live::Failed);
  }
  { // voice server down: a few tries, more and more apart
    World w; w.voice_server = false; w.close(false, 4015); w.run(560);
    const int joins = w.joins(); assert(joins > 4 && joins <= 1 + VoiceRecovery::kVoiceAttempts);
    w.run(600); assert(w.joins() == joins && w.quiet() && w.c._voice_status.state == Voice::Failed);
  }
  { // refusals are final
    for (int code : {4004, 4016, 4017, 4021, 4022, -2}) {
      World w; auto *v = w.find(false);
      if (code == -2) v->context.getVoiceHandler().onClosed(*v, -2); else w.close(false, code);
      w.run(120); assert(w.quiet() && w.joins() == 1 && w.c._voice_status.close_code == code);
    }
  }
  { // Gateway lost while rejoining: that try does not count
    World w; w.voice_server = false; w.close(false, 1006);
    for (int i = 0; i < 12; ++i) { w.run(6); w.gateway(false); w.run(4); w.gateway(true); }
    w.voice_server = true; w.run(12); assert(w.talking() && w.live());
  }
  { // a first join that fails is reported, not repeated
    World w(false); w.c.disconnectVoiceChannel(); w.voice_server = false; const int joins = w.joins();
    w.c.joinVoiceChannel(1, 43); w.run(120);
    assert(w.joins() == joins + 1 && w.c._voice_status.state == Voice::Failed && w.quiet());
    w.c.joinVoiceChannel(1, 43); w.run(2); w.gateway(false); w.run(2);
    assert(w.c._voice_status.state == Voice::Failed && w.says("Try again"));
    w.gateway(true); w.run(60); assert(w.joins() == joins + 2);
  }
  { // back online: told once to the Gateway
    World w(false); NetworkWatch::next = NetworkWatch::Event::Back; w.run(3); assert(w.c.restored == 1);
  }
  puts("Voice and Go Live recovery tests passed");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-recovery-") as temp:
    temp = Path(temp)
    cpp = temp / "recovery.cpp"
    cpp.write_text("#include <map>\n#include <queue>\n" + fakes + context + middle + protocol +
                   close_all + "}\nclass SwiscordClient;\n" + nx + events + moved + calls + voice + checks,
                   encoding="utf-8")
    binary = temp / "recovery"
    subprocess.run([
        "g++", "-std=c++17", "-O1", "-Wno-deprecated-declarations",
        "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
        "-I" + str(ROOT / "include"), "-I" + str(SD / "include"),
        "-I" + str(SD / "include/sleepy_discord"),
        str(cpp), str(ROOT / "common/src/ipc_structures.cpp"), str(ROOT / "common/src/language.cpp"), "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary)], check=True)
