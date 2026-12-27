#!/usr/bin/env python3
"""Private calls: ringing, answering, declining and calling, with a fake Discord."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
# The production code and the fakes of the recovery test, without its checks.
recovery = (ROOT / "tests/test_voice_recovery.py").read_text(encoding="utf-8")
exec(recovery[:recovery.index("checks = r'''")])

# Here what leaves for the Gateway is the real thing.
fake = block(middle, "  void connectToVoiceChannel(VoiceContext &v, VoiceMode) {", "  struct Reply")
middle = swap(middle, fake, """  void connectToVoiceChannel(VoiceContext &, VoiceMode);
  bool updateVoiceMode(Snowflake<Server>, Snowflake<Channel>, bool, bool);
  std::function<void(const std::string &)> gateway;
""")
middle = swap(middle, "    sent.push_back(m); return true;", "    sent.push_back(m); if (gateway) gateway(m); return true;")
protocol = block(client, "\tvoid BaseDiscordClient::connectToVoiceChannel(VoiceContext&",
                 "\tVoiceContext& BaseDiscordClient::connectToVoiceChannel(Snowflake") + protocol
fakes = swap(fakes, "struct VoiceState { Snowflake<User> userID; Snowflake<Channel> channelID; };",
             "struct Person { std::string username, globalName, avatar; }; struct ServerMember { std::string nick; Person user; };\\n"
             "struct VoiceState { Snowflake<User> userID; Snowflake<Channel> channelID; Snowflake<Server> serverID; ServerMember serverMember; "
             "bool mute = false, selfMute = false, suppress = false, deaf = false, selfDeaf = false, selfStream = false; };".replace("\\n", "\n"))
moved = (block(swiscord, "static std::string member_name(", "void SwiscordClient::onMemberChunk(") +
         block(swiscord, "void SwiscordClient::setSelfVoiceMode(", "void SwiscordClient::joinVoiceChannel") +
         block(swiscord, "void SwiscordClient::announce(", "bool SwiscordClient::haveRole("))
# Who appears among the people before answering.
moved += ("void SwiscordClient::ringers(int64_t serverId, IPCStruct::Snapshot &snapshot) {\n  auto &out = snapshot.members;\n"
          "  const int64_t channel = _voice_status.channel.id;\n  snapshot.self.id = getID().number();\n" +
          block(swiscord, "  // Those whose phone is ringing", "  if (isConnected() && serverId > 0) {") + "}\n")
nx = swap(nx, "  void onEditVoiceState(const SleepyDiscord::VoiceState &);", """  void onEditVoiceState(const SleepyDiscord::VoiceState &);
  struct { float get(int64_t) const { return 1; } } _user_volumes; void ringers(int64_t, IPCStruct::Snapshot &);
  void announce(int64_t, int64_t, int64_t, uint32_t); void setSelfVoiceMode(const IPCStruct::SelfVoiceMode &);""")

checks = r'''
#include <set>
using Voice = IPCStruct::VoiceConnectionState;
constexpr int64_t D = IPCStruct::direct_messages, ME = 333, MARCO = 900, GIULIA = 901, CHAT = 501, GROUP = 502;
struct World {
  // ---- Discord
  struct Call { std::set<int64_t> in, ringing; };
  std::map<int64_t, Call> live; int64_t mine = 0;
  std::deque<std::function<void()>> events;
  std::vector<std::string> requests; bool ringable = true, broken = false, unsaid = false, state_first = false;
  static std::string ids(const std::set<int64_t> &list) { std::string s; for (auto i : list) s += (s.empty() ? "\"" : ",\"") + std::to_string(i) + "\""; return "[" + s + "]"; }
  void call(const char *name, int64_t channel, const std::string &more) {
    events.push_back([=] { const std::string raw = std::string("{\"op\":0,\"s\":4,\"t\":\"") + name + "\",\"d\":{\"channel_id\":\"" + std::to_string(channel) + "\"" + more + "}}";
      assert(PrivateCalls::is_call(raw)); c.onCallEvent(raw); }); }
  void created(int64_t channel) {
    std::string states; for (auto i : live[channel].in) states += (states.empty() ? "" : ",") + ("{\"user_id\":\"" + std::to_string(i) + "\",\"channel_id\":\"" + std::to_string(channel) + "\",\"self_mute\":false}");
    call("CALL_CREATE", channel, ",\"region\":\"milan\",\"message_id\":\"1\",\"ringing\":" + ids(live[channel].ringing) + ",\"voice_states\":[" + states + "]"); }
  void updated(int64_t channel) { call("CALL_UPDATE", channel, ",\"ringing\":" + ids(live[channel].ringing)); }
  void state(int64_t user, int64_t channel) { events.push_back([=] { SleepyDiscord::VoiceState s; s.userID = user; if (channel) s.channelID = channel; c.onEditVoiceState(s); }); }
  void leave(int64_t user, int64_t channel) {
    if (!live.count(channel) || !live[channel].in.erase(user)) return;
    state(user, 0); if (live[channel].in.empty()) { live.erase(channel); call("CALL_DELETE", channel, ""); } }
  void enter(int64_t user, int64_t channel) {
    const bool first = !live.count(channel); auto &l = live[channel]; l.in.insert(user);
    if (first && !state_first) created(channel);
    state(user, channel); if (first && state_first) created(channel);
    if (l.ringing.erase(user)) updated(channel); }
  void calls_us(int64_t who, int64_t channel) { live[channel].in.insert(who); live[channel].ringing.insert(ME); created(channel); }
  void calls_quietly(int64_t who, int64_t channel) { live[channel].in.insert(who); created(channel); }  // and no phone rings, as seen on a real console
  void gateway(const std::string &m) {
    const auto has = [&](const char *t) { return m.find(t) != std::string::npos; };
    if (has("\"op\":13")) { for (auto &l : live) if (has(std::to_string(l.first).c_str())) created(l.first); return; }
    if (!has("\"op\":4") && !has("\"op\": 4")) return;
    rapidjson::Document d; d.Parse(m.c_str()); const auto &to = d["d"]["channel_id"];
    const int64_t next = to.IsNull() || !d["d"]["guild_id"].IsNull() ? 0 : std::stoll(to.GetString());
    if (mine && mine != next) leave(ME, mine);
    if (next && next != mine) enter(ME, next);
    mine = next; }
  ChatService::Reply fetch(const std::string &key, const std::string &method, const std::string &path, const std::string &body) {
    assert(key == "key"); requests.push_back(method + " " + path); ChatService::Reply r; r.status = 200; if (broken && method == "GET") { r.status = 500; return r; }
    const int64_t channel = std::stoll(path.substr(9));
    if (method == "GET") { r.text = ringable ? "{\"ringable\":true}" : "{\"ringable\":false}"; return r; }
    assert(live.count(channel)); auto &l = live[channel];
    if (path.find("/stop-ringing") != std::string::npos) { l.ringing.erase(ME); assert(body == "{}"); }
    else { assert(l.in.count(ME) && body == "{\"recipients\":null}"); l.ringing = {MARCO}; if (channel == GROUP) l.ringing.insert(GIULIA); for (auto i : l.in) l.ringing.erase(i); }
    r.status = 204; if (unsaid) l.ringing.clear(); else updated(channel); return r; }

  // ---- the console
  PrivateCalls calls{[this](const std::string &k, const std::string &m, const std::string &p, const std::string &b) { return fetch(k, m, p, b); }, [] { return int64_t(Utils::now); }};
  SwiscordClient c;
  World() {
    c._calls = &calls; c.BaseDiscordClient::gateway = [this](const std::string &m) { gateway(m); };
    auto one = IPCStruct::create_discord_channel("Marco", D, CHAT, IPCStruct::DiscordChannelType::DM); one.userId = MARCO;
    c.friends = {one, IPCStruct::create_discord_channel("Torneo", D, GROUP, IPCStruct::DiscordChannelType::GROUP_DM)};
    c.onReady(); c.getDirectChannels(); c._people[GIULIA] = IPCStruct::create_discord_user(GIULIA, "Giulia", ""); c.lists = 0; }
  void step() {  // half a second
    Utils::now += 500; c.tick(); calls.step();
    if (!c.up) { events.clear(); return; }
    while (!events.empty()) { auto next = std::move(events.front()); events.pop_front(); next(); }
    std::vector<SleepyDiscord::VoiceContext *> waiting(c.waitingVoiceContexts.begin(), c.waitingVoiceContexts.end());
    for (auto *w : waiting) {
      if (!w->goLive && w->isPrivate() && w->getChannelID().number() != mine) continue;
      c.voiceConnections.emplace_front(&c, *w); c.waitingVoiceContexts.remove(w);
      auto &v = c.voiceConnections.front(); w->getVoiceHandler().onCryptoState(v, 4, false); w->getVoiceHandler().onReady(v); } }
  void run(int seconds) { for (int i = 0; i < seconds * 2; ++i) step(); }
  int count(const std::string &text) { int n = 0; for (auto &m : c.sent) n += m.find(text) != std::string::npos; return n; }
  int joins() { return count("\"channel_id\": \""); }
  int asked(const char *what) { int n = 0; for (auto &r : requests) n += r.find(what) == r.size() - std::strlen(what); return n; }
  int heard(const std::string &s) { int n = 0; for (size_t at = 0; (at = c.heard.find(s, at)) != std::string::npos; ++at) ++n; return n; }
  int told_us() { int n = 0; for (size_t at = 0; (at = c.told.find("Incoming call...", at)) != std::string::npos; ++at) ++n; return n; }
  bool rings(int64_t channel) { return c._incoming.channel.id == channel; }
  bool says(const char *t) { return std::strstr(c._voice_status.detail, t); }
  bool talking(int64_t channel) { return c._voice_status.state == Voice::Connected && c._voice_status.channel.id == channel && mine == channel; }
  bool out() { return !mine && c.voiceContexts.empty() && c.voiceConnections.empty() && c.waitingVoiceContexts.empty() && !c._dialing && !c._dial_waiting; }
  void lost() { c.up = false; for (auto &v : c.voiceConnections) { v.processCloseCode(1006); break; } c.onDisconnect(); if (mine) { const auto was = mine; mine = 0; leave(ME, was); } }
};
void message(World &w, int64_t channel) {  // "started a call", as onMessageEvent does
  Alerts::Mention m; m.call = true; m.channel = channel; m.user = MARCO; m.author = "Marco";
  if (w.c._incoming.channel.id != channel) w.c._late = {Utils::now + 3000, m};
}
int main() {
  for (bool state_first : {false, true}) {  // we call, they answer, they go, we go
    World w; w.state_first = state_first; w.c.callPrivateChat(CHAT);
    assert(w.c._voice_status.state == Voice::Connecting && w.says("Calling") && !w.joins());
    w.c.callPrivateChat(CHAT); w.run(3);
    assert(w.talking(CHAT) && w.joins() == 1 && w.count("\"op\": 4,\"d\": {\"guild_id\": null,\"channel_id\": \"501\"") == 1);
    assert(w.asked("GET channels/501/call") == 1 && w.asked("POST channels/501/call/ring") == 1);
    assert(w.says("ringing") && w.calls.rings(CHAT, MARCO) && std::string(w.c._voice_status.channel.name) == "Marco");
    w.run(20); assert(w.heard("calling;") >= 5 && w.heard("calling;") <= 7 && w.asked("/ring") == 1);
    w.c.setSelfVoiceMode({true, false}); assert(w.count("{\"guild_id\":null,\"channel_id\":\"501\",\"self_mute\":true") == 1);
    w.enter(MARCO, CHAT); w.run(1); const int before = w.heard("calling;");
    assert(w.says("You are in voice") && w.c.told.find("Marco: Is now in voice with you") != std::string::npos);
    w.run(30); assert(w.heard("calling;") == before);
    w.c.setGoLive(true); assert(w.count(R"("type":"call","guild_id":null,"channel_id":"501")") == 1 && w.count("call:501:333")); w.run(2);
    assert(w.c._go_live_status.state == IPCStruct::GoLiveState::Live);
    w.leave(MARCO, CHAT); w.run(1); assert(w.talking(CHAT) && w.says("alone") && w.heard("calling;") == before);
    w.c.disconnectVoiceChannel(); if (w.mine) w.gateway(R"({"op":4,"d":{"guild_id":null,"channel_id":null}})");
    w.run(3); assert(w.out() && w.live.empty() && !w.calls.has(CHAT) && w.c._voice_status.state == Voice::Disconnected && w.joins() == 1);
    assert(w.c._voice_members.entries().empty() && w.c.lists == 0);
  }
  { // nobody answers; then they do not want to; a phone that cannot ring
    World w; w.c.callPrivateChat(CHAT); w.run(3); w.live[CHAT].ringing.clear(); w.updated(CHAT); w.run(1);
    assert(w.says("Nobody has answered") && w.talking(CHAT));
    World z; z.ringable = false; z.c.callPrivateChat(CHAT); z.run(3);
    assert(z.out() && !z.joins() && z.c._voice_status.state == Voice::Failed && z.says("does not let you") && z.live.empty());
    World x; x.broken = true; x.c.callPrivateChat(CHAT); x.run(8); assert(x.talking(CHAT) && x.asked("/ring") == 1);  // in doubt, try
  }
  { // Discord never says whose phone rings: ours tells it for half a minute
    World w; w.unsaid = true; w.c.callPrivateChat(CHAT); w.run(3); assert(w.talking(CHAT) && w.says("ringing") && w.asked("/ring") == 1);
    w.run(20); assert(w.says("ringing") && w.heard("calling;") >= 5); w.updated(CHAT); w.run(1); assert(w.says("ringing"));
    w.run(12); assert(w.says("Nobody has answered")); const int end = w.heard("calling;"); w.run(20); assert(w.heard("calling;") == end && w.asked("/ring") == 1);
    World z; z.unsaid = true; z.c.callPrivateChat(CHAT); z.run(5); z.enter(MARCO, CHAT); z.run(1); assert(z.says("You are in voice")); z.leave(MARCO, CHAT); z.run(1); assert(z.says("alone"));
    World x; x.unsaid = true; x.c.callPrivateChat(CHAT); x.run(5); x.c.disconnectVoiceChannel(); assert(x.c._calling_until == -1);
  }
  { // changing one's mind before entering, or for another channel
    World w; w.c.callPrivateChat(CHAT); w.c.disconnectVoiceChannel(); w.run(5); assert(w.out() && !w.joins() && !w.asked("/ring"));
    World z; z.c.callPrivateChat(CHAT); z.c.joinVoiceChannel(1, 42); z.run(5); assert(!z.asked("/ring") && z.c._voice_status.channel.id == 42 && z.joins() == 1 && z.live.empty());
  }
  { // a group: no question before. Already going on: only in.
    World w; w.c.callPrivateChat(GROUP); w.run(3); assert(w.talking(GROUP) && !w.asked("/call") && w.asked("502/call/ring") == 1);
    assert(w.calls.rings(GROUP, MARCO) && w.calls.rings(GROUP, GIULIA));
    const auto shown = [&](int64_t server) { auto s = std::make_unique<IPCStruct::Snapshot>(); w.c.ringers(server, *s); std::string names; for (size_t i = 0; i < s->members.size; ++i) { const auto &m = s->members.items[i]; assert(m.channelId == GROUP && m.flags == IPCStruct::MemberFlag::Ringing); names += std::string(m.user.name) + ";"; } return names; };
    assert(shown(D) == "Marco;Giulia;" && shown(1) == "Marco;Giulia;");  // from any page, it is our call
    w.live[GROUP].ringing.erase(MARCO); w.updated(GROUP); w.enter(GIULIA, GROUP); w.run(1); assert(w.says("You are in voice") && shown(D).empty());
    World z; z.live[GROUP].in = {GIULIA}; z.c.lookForCall(GROUP); z.run(1); assert(z.count("\"op\":13") == 1 && z.calls.has(GROUP) && !z.c._incoming.channel.id);
    z.c.lookForCall(GROUP); assert(z.count("\"op\":13") == 1);
    z.c.callPrivateChat(GROUP); z.run(4); assert(z.talking(GROUP) && !z.asked("/ring") && z.says("You are in voice"));
  }
  for (bool message_first : {false, true}) {  // they call us
    World w; if (message_first) message(w, CHAT);
    w.calls_us(MARCO, CHAT); w.run(1); if (!message_first) message(w, CHAT);
    assert(w.c._incoming.channel.id == CHAT && std::string(w.c._incoming.caller.name) == "Marco" && w.c.told == "Marco: Incoming call...;");
    w.run(5); assert(w.heard("ring;") == 3 && w.told_us() == 1); w.run(4); assert(w.heard("ring;") == 4 && w.told_us() == 2 && w.c.told.find("missed") == std::string::npos);
    w.c.joinVoiceChannel(D, CHAT); assert(!w.c._incoming.channel.id); w.run(3);
    const int rings = w.heard("ring;"); w.run(10);
    assert(w.talking(CHAT) && w.says("You are in voice") && !w.asked("/ring") && !w.asked("/stop-ringing") && w.heard("ring;") == rings && w.c.told.find("missed") == std::string::npos);
    w.leave(MARCO, CHAT); w.run(1); assert(w.says("alone"));
  }
  { // no thanks: on every device. And then they give up.
    World w; w.calls_us(MARCO, CHAT); w.run(1); w.c.declineCall(CHAT); assert(!w.c._incoming.channel.id); const int rings = w.heard("ring;");
    w.run(6); assert(w.asked("501/call/stop-ringing") == 1 && w.heard("ring;") == rings && !w.joins() && w.out() && w.calls.has(CHAT));
    w.leave(MARCO, CHAT); w.run(1); assert(!w.calls.has(CHAT));
    w.calls_us(MARCO, CHAT); w.run(1); assert(w.c._incoming.channel.id == CHAT); w.leave(MARCO, CHAT); w.run(1); assert(!w.c._incoming.channel.id && w.c._voice_status.state == Voice::Disconnected);
    w.calls_us(MARCO, CHAT); w.run(70); assert(!w.c._incoming.channel.id);  // it does not ring for ever
    const int end = w.heard("ring;"); w.run(20); assert(w.heard("ring;") == end);
  }
  for (bool message_first : {false, true}) {  // Discord never says that our phone rings
    const auto called = [&](World &w) { if (message_first) message(w, CHAT); w.calls_quietly(MARCO, CHAT); if (!message_first) { w.run(1); assert(w.rings(0)); message(w, CHAT); } w.run(1); assert(w.rings(CHAT) && std::string(w.c._incoming.caller.name) == "Marco" && w.told_us() == 1 && w.heard("ring;") == 1); };
    World w; called(w); w.run(30); assert(w.rings(CHAT) && w.heard("ring;") >= 11 && w.told_us() == 4 && w.c.told.find("missed") == std::string::npos);
    const int over = w.c.notices.over; w.c.joinVoiceChannel(D, CHAT); assert(w.rings(0) && w.c.notices.over == over + 1); const int rings = w.heard("ring;"); w.run(10);
    assert(w.talking(CHAT) && w.says("You are in voice") && w.heard("ring;") == rings && w.told_us() == 4);
    w.c.disconnectVoiceChannel(); if (w.mine) w.gateway(R"({"op":4,"d":{"guild_id":null,"channel_id":null}})"); w.run(10); assert(w.out() && w.live.count(CHAT) && w.rings(0));  // we have left them there: it does not start again
    World no; called(no); no.c.declineCall(CHAT); no.run(20); assert(no.rings(0) && no.asked("501/call/stop-ringing") == 1 && no.heard("ring;") == 1 && no.c.notices.over && no.out() && no.c.told.find("missed") == std::string::npos);
    World gone; called(gone); gone.leave(MARCO, CHAT); gone.run(1); assert(gone.rings(0) && !gone.calls.has(CHAT)); gone.run(9); assert(gone.heard("ring;") == 1 && gone.told_us() == 1);
    World alone; called(alone); alone.state(MARCO, 0); alone.run(1); assert(alone.rings(0) && alone.calls.has(CHAT));  // the end of the call comes later, or never
    World other; called(other); other.state(ME, CHAT); other.run(9); assert(other.rings(0) && other.told_us() == 1);  // answered on the telephone
    World long_; called(long_); long_.run(70); assert(long_.rings(0)); const int end = long_.heard("ring;"); long_.run(20); assert(long_.heard("ring;") == end && end <= 26);
    World moved; called(moved); moved.updated(CHAT); moved.run(3); assert(moved.rings(CHAT));  // another region: nothing about phones
    moved.live[CHAT].ringing = {ME}; moved.updated(CHAT); moved.run(1); assert(moved.rings(CHAT) && !moved.calls.assumed(CHAT) && moved.c.notices.over == 0);
    moved.live[CHAT].ringing.clear(); moved.updated(CHAT); moved.run(1); assert(moved.rings(0));  // now it does say: declined on the telephone
    World lost; called(lost); lost.c.up = false; lost.run(9); assert(lost.heard("ring;") == 1 && lost.told_us() == 1); lost.live.clear(); lost.c.up = true; lost.c.onReady(); lost.run(9); assert(lost.rings(0) && lost.c.notices.over == 1 && lost.heard("ring;") == 1);
  }
  { // with Swiscord open there is the card: it rings, and the notice comes when it is closed
    World w; w.c.open = true; w.calls_us(MARCO, CHAT); w.run(12); assert(w.rings(CHAT) && w.heard("ring;") >= 4 && w.told_us() == 0);
    w.c.open = false; w.run(1); assert(w.told_us() == 1); w.c.open = true; w.run(9); w.c.open = false; w.run(1); assert(w.told_us() == 2);
  }
  { // it does not ring for us: others only, nobody there, already in on the telephone
    World w; w.live[GROUP].in = {GIULIA}; w.live[GROUP].ringing = {MARCO}; w.created(GROUP); message(w, GROUP); w.run(5); assert(w.rings(0) && w.c.told == "Marco missed;" && !w.heard("ring;"));
    World z; z.live[CHAT]; z.created(CHAT); message(z, CHAT); z.run(5); assert(z.rings(0) && z.c.told == "Marco missed;");
    World x; x.live[CHAT].in = {ME, MARCO}; x.created(CHAT); x.state(ME, CHAT); x.run(1); message(x, CHAT); x.run(2); assert(x.rings(0) && !x.heard("ring;"));
    World g; g.calls_quietly(GIULIA, GROUP); message(g, GROUP); g.run(1); assert(g.rings(GROUP) && g.c.told == "Giulia in Torneo: Incoming call...;");
  }
  { // two at once, and one while talking: it rings once and nothing is interrupted
    World w; w.c.callPrivateChat(CHAT); w.run(2); w.enter(MARCO, CHAT); w.run(1); w.c.heard.clear(); w.c.told.clear();
    w.calls_us(GIULIA, GROUP); w.run(4); assert(w.c.told == "Giulia in Torneo: Incoming call...;"); w.run(8); assert(w.talking(CHAT) && w.heard("ring;") == 1 && w.told_us() == 2);
    w.c.joinVoiceChannel(D, GROUP); w.run(3); assert(w.talking(GROUP) && w.live[CHAT].in.count(MARCO) && !w.live[CHAT].in.count(ME) && w.asked("/ring") == 1);
    World z; z.calls_us(MARCO, CHAT); z.calls_us(GIULIA, GROUP); z.run(1); assert(z.c._incoming.channel.id == CHAT);
    z.c.declineCall(CHAT); assert(z.c._incoming.channel.id == GROUP);
  }
  { // started and gone before the phone rang: told as a message
    World w; message(w, CHAT); w.run(2); assert(w.c.told.empty()); w.run(3); assert(w.c.told == "Marco missed;"); w.run(10); assert(w.c.told == "Marco missed;");
  }
  { // Discord ends it: no error
    World w; w.c.callPrivateChat(CHAT); w.run(3); w.live.erase(CHAT); w.mine = 0; w.call("CALL_DELETE", CHAT, ""); w.run(1); assert(w.out() && w.c._voice_status.state == Voice::Disconnected);
    World z; z.c.callPrivateChat(CHAT); z.run(3); z.c.voiceConnections.front().processCloseCode(4022); assert(z.says("has ended")); z.live.erase(CHAT); z.mine = 0; z.call("CALL_DELETE", CHAT, ""); z.run(1); assert(z.out() && z.c._voice_status.state == Voice::Disconnected);
    // A breakdown on their side is not an end.
    World x; x.c.callPrivateChat(CHAT); x.run(3); x.call("CALL_DELETE", CHAT, ",\"unavailable\":true"); x.run(1); assert(x.c._voice_status.state == Voice::Connected && x.calls.has(CHAT));
  }
  for (bool still_there : {true, false}) for (int late : {0, 6}) {  // the network drops in the middle
    World w; w.c.callPrivateChat(CHAT); w.run(3); w.enter(MARCO, CHAT); w.run(2); w.lost(); w.run(10); assert(w.c._voice_status.state == Voice::Reconnecting);
    if (!still_there) w.live.erase(CHAT);
    w.c.up = true; w.c.onReady();
    auto answer = std::move(w.events); w.events.clear(); w.run(late); for (auto &e : answer) w.events.push_back(e);  // Discord takes its time
    w.run(25);
    if (still_there) assert(w.talking(CHAT) && w.joins() == 2 && w.says("You are in voice"));
    else assert(w.out() && w.joins() == 1 && w.c._voice_status.state == Voice::Failed && w.says("has ended") && w.live.empty());
    assert(w.asked("/ring") == 1);
  }
  { // somebody new: names are asked once
    World w; w.run(6); w.c._people.clear(); w.c.friends[0].userId = 0; w.calls_us(905, CHAT); w.run(3); assert(w.c.lists == 1 && std::string(w.c._incoming.caller.name) == "Marco");
  }
  { // what may arrive wrong
    World w; for (const char *raw : {"", "{", "{\"t\":\"CALL_CREATE\"}", "{\"t\":\"CALL_CREATE\",\"d\":null}", "{\"t\":\"CALL_CREATE\",\"d\":{}}", "{\"t\":\"CALL_CREATE\",\"d\":{\"channel_id\":\"x\",\"ringing\":[1]}}",
                                     "{\"t\":\"CALL_UPDATE\",\"d\":{\"channel_id\":\"7\",\"ringing\":{\"a\":1}}}", "{\"t\":\"CALL_CREATE\",\"d\":{\"channel_id\":\"8\",\"ringing\":[null,3,\"333x\"],\"voice_states\":[4,null,{}]}}"}) w.c.onCallEvent(raw);
    assert(!w.c._incoming.channel.id && w.calls.all().size() == 2);
    for (int i = 100; i < 200; ++i) w.c.onCallEvent("{\"t\":\"CALL_CREATE\",\"d\":{\"channel_id\":\"" + std::to_string(i) + "\",\"ringing\":[]}}"); assert(w.calls.all().size() == PrivateCalls::most);
  }
  { // requests: slowed down, repeated, forgotten with the account
    int64_t now = 0; int status = 429; std::vector<std::string> seen; PrivateCalls p([&](const std::string &, const std::string &m, const std::string &path, const std::string &) { seen.push_back(m + path); ChatService::Reply r; r.status = status; r.retry_ms = 2000; return r; }, [&] { return now; });
    p.ring(5); assert(!p.step()); p.account("key"); p.ring(5); assert(p.step() && !p.step() && seen.size() == 1); now = 1999; assert(!p.step()); now = 2000; status = 204; assert(p.step() && !p.step() && seen.size() == 2);
    status = 0; p.check(5); for (int i = 0; i < 20; ++i) { now += 3000; p.step(); } assert(seen.size() == 5); PrivateCalls::Answer a; assert(p.answer(a) && a.allowed && !p.answer(a));
    p.check(6); p.forget(); now += 9000; assert(!p.step() && !p.answer(a)); p.ring(0); p.ring(-1); p.account("key"); assert(!p.step());
  }
  puts("Private calls: ringing, answering, declining and calling tests passed");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-calls-") as temp:
    temp = Path(temp)
    cpp = temp / "calls.cpp"
    cpp.write_text("#include <map>\n#include <queue>\n#include <deque>\n" + fakes + context + middle + protocol +
                   close_all + "}\nclass SwiscordClient;\n" + nx + events + moved + calls + voice + checks,
                   encoding="utf-8")
    binary = temp / "calls"
    subprocess.run([
        "g++", "-std=c++17", "-O1", "-Wno-deprecated-declarations",
        "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
        "-I" + str(ROOT / "include"), "-I" + str(SD / "include"),
        "-I" + str(SD / "include/sleepy_discord"),
        str(cpp), str(ROOT / "common/src/ipc_structures.cpp"), str(ROOT / "common/src/language.cpp"), "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary)], check=True)
