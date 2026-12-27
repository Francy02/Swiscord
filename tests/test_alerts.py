#!/usr/bin/env python3
"""Notices over the game and short sounds.

Run with: python3 tests/test_alerts.py [--wav FOLDER]
"""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]

source = r'''
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <swiscord/alerts.hpp>

std::string event(const std::string &more, const char *text = "ciao <@77>", const char *author = "5", const char *type = "MESSAGE_CREATE", int kind = 0) {
  return std::string(R"({"t":")") + type + R"(","s":3,"op":0,"d":{"id":"900","guild_id":"50","channel_id":"7","type":)" + std::to_string(kind) +
         R"(,"content":")" + text + R"(","author":{"id":")" + author + R"(","username":"marco_92","global_name":"Marco"})" + more + "}}";
}
const std::string us = R"(,"mentions":[{"id":"77","username":"val","global_name":"Filiberto"}])";

std::string wav(int channels, int hz, int bits, const std::vector<int16_t> &samples, int format = 1, bool extra = false) {
  const auto n = [](uint32_t v, int b) { std::string s; for (int i = 0; i < b; ++i) s += char(v >> (8 * i)); return s; };
  std::string body = "WAVE";
  if (extra) body += "LIST" + n(3, 4) + "abc" + std::string(1, 0);
  body += "fmt " + n(16, 4) + n(format, 2) + n(channels, 2) + n(hz, 4) + n(hz * channels * 2, 4) + n(channels * 2, 2) + n(bits, 2);
  body += "data" + n(samples.size() * 2, 4) + std::string(reinterpret_cast<const char *>(samples.data()), samples.size() * 2);
  return "RIFF" + n(body.size(), 4) + body;
}

int main(int argc, char **argv) {
  Language::use("it");
  Alerts::Mention m;
  // Who is told: the person, everyone, one of the roles.
  assert(Alerts::read_mention(event(us), 77, m) && m.direct && m.server == 50 && m.channel == 7 && m.author == "Marco" && m.user == 5 && m.text == "ciao @Filiberto");
  assert(Alerts::read_mention(event(R"(,"mention_everyone":true)"), 77, m) && m.direct);
  assert(Alerts::read_mention(event(R"(,"mention_roles":["60","61"])"), 77, m) && !m.direct && m.roles == (std::vector<int64_t>{60, 61}));
  // Everything else is quiet.
  assert(!Alerts::read_mention(event(""), 77, m) && !Alerts::read_mention(event(us), 78, m) && !Alerts::read_mention(event(us), 0, m));
  assert(!Alerts::read_mention(event(us, "x", "77"), 77, m));                          // written by us
  assert(!Alerts::read_mention(event("", "\\\"77\\\" e \\\"mention_everyone\\\":true"), 77, m));  // only words
  assert(!Alerts::read_mention(event(us, "x", "5", "MESSAGE_UPDATE"), 77, m));          // an edit
  assert(!Alerts::read_mention(event(us, "x", "5", "MESSAGE_CREATE", 7), 77, m));       // "joined the server"
  assert(!Alerts::read_mention(event(us).substr(0, 150), 77, m) && !Alerts::read_mention("", 77, m));
  // A private chat: everything there is for us, except our own words.
  const auto direct = [](std::string text) { text.replace(text.find("\"guild_id\":\"50\","), 16, ""); return text; };
  assert(Alerts::read_mention(direct(event("", "ci sei?")), 77, m) && m.direct && m.server == -1 && m.channel == 7 && m.user == 5 && m.text == "ci sei?");
  assert(!Alerts::read_mention(direct(event("", "x", "77")), 77, m) && !Alerts::read_mention(direct(event("", "x", "5", "MESSAGE_CREATE", 4)), 77, m));
  assert(Alerts::read_mention(direct(event("", "", "5", "MESSAGE_CREATE", 3)), 77, m));  // calls us
  assert(Alerts::read_mention(direct(event(R"(,"message_reference":{"guild_id":"60","channel_id":"1","type":1})")), 77, m) && m.server == -1);  // forwarded
  assert(!Alerts::read_mention(event(R"(,"message_reference":{"guild_id":"50","channel_id":"7"})"), 77, m));  // an answer to others
  { int64_t where = 0; int left = 9;
    assert(Alerts::read_ack(R"({"t":"MESSAGE_ACK","s":4,"op":0,"d":{"version":8,"message_id":"9","channel_id":"7"}})", where, left) && where == 7 && left == 0);
    assert(Alerts::read_ack(R"({"t":"MESSAGE_ACK","d":{"mention_count":3,"channel_id":"8"}})", where, left) && where == 8 && left == 3);
    assert(!Alerts::read_ack(event(""), where, left) && !Alerts::read_ack(R"({"t":"MESSAGE_ACK","d":null})", where, left)); }
  assert(Alerts::is_message(event("")) && !Alerts::is_message(R"({"t":"GUILD_UPDATE","d":{"name":"MESSAGE_CREATE"}})"));

  // The text of a notice.
  assert(Alerts::shorten("  a\n\nb\tc  ", 50) == "a b c");
  assert(Alerts::shorten("perché", 5) == "perch..." && Alerts::shorten("perché", 6) == "perché" && Alerts::shorten("日本語", 4) == "日本..." && Alerts::shorten("Привет", 6) == "Привет" && Alerts::shorten("abc def", 4) == "abc...");
  // One line of Ultrahand, with room for the time.
  assert(Alerts::title("Marco", "") == "Marco" && Alerts::title("Marco", "#generale") == "Marco in #generale");
  for (const std::string who : {"Al", "Una persona con un nome molto lungo davvero"}) for (const std::string where : {"#g", "#un-canale-con-un-nome-lunghissimo-davvero"}) assert(Alerts::width(Alerts::title(who, where)) <= 34 && Alerts::title(who, where).find(" in #") != std::string::npos);
  assert(Alerts::file("a", "b", 1, true).find("\"title\":\"a\",\"show_time\":\"false\"") != std::string::npos && Alerts::file("a", "b", 1).find("show_time") == std::string::npos);
  // Only private chats, when the text channels of servers are hidden.
  assert(!Alerts::read_mention(event(us), 77, m, false) && !Alerts::read_mention(event(R"(,"message_reference":{"guild_id":"50","channel_id":"7"},"mentions":[{"id":"77"}])"), 77, m, false));
  assert(Alerts::read_mention(direct(event("", "ci sei?")), 77, m, false) && Alerts::read_mention(direct(event(R"(,"message_reference":{"guild_id":"60","channel_id":"1","type":1})")), 77, m, false));
  const std::string file = Alerts::file("Marco \"M\"", "una\\riga", 4000);
  assert(file == R"({"title":"Marco \"M\"","text":"una\\riga","font_size":22,"duration":4000,"silent":true})");

  Alerts::Limiter limiter;
  for (int i = 0; i < 4; ++i) assert(limiter.allow(1000 + i));
  assert(!limiter.allow(1100) && !limiter.allow(10999) && limiter.allow(11000) && !limiter.allow(11000));

  // Our own call. Encryption is negotiated again when others come in: silence.
  using V = IPCStruct::VoiceConnectionState; using G = IPCStruct::GoLiveState;
  Alerts::CallCues cues; IPCStruct::VoiceStatus voice{}; IPCStruct::GoLiveStatus live{}; std::string heard;
  const auto at = [&](V v, G g) { voice.state = v; live.state = g; heard.clear(); cues.update(voice, live, [&](Sound s) { heard += std::string(sound_name(s)) + ";"; }); return heard; };
  assert(at(V::Disconnected, G::Off) == "" && at(V::Connecting, G::Off) == "" && at(V::Connected, G::Off) == "join;" && at(V::Connected, G::Off) == "");
  assert(at(V::Connecting, G::Off) == "" && at(V::Connected, G::Off) == "");
  assert(at(V::Connected, G::Starting) == "" && at(V::Connected, G::Live) == "stream_on;" && at(V::Connected, G::Off) == "stream_off;");
  at(V::Connected, G::Live); assert(at(V::Disconnected, G::Off) == "leave;" && at(V::Failed, G::Failed) == "");
  at(V::Connected, G::Off); assert(at(V::Reconnecting, G::Off) == "leave;" && at(V::Connecting, G::Off) == "" && at(V::Connected, G::Off) == "join;");

  // Answered while it rings: the sound fades at once, without a click, and the others go on.
  for (const bool own : {false, true}) for (const int at : {0, 960, 9600, 86000}) {
    SoundBoard board, alone; if (own) board.play(std::vector<int16_t>(200000, 6000), 0, Sound::Ring); else board.play(Sound::Ring);
    const auto next = [](SoundBoard &b) { int16_t out[2] = {0}; b.mix(out, 1); return int(out[0]); };
    int last = 0; for (int i = 0; i < at; ++i) last = next(board);
    board.stop(Sound::Join); board.stop(Sound::Ring); board.stop(Sound::Ring); int frames = 0, jump = 0; if (!at) last = own ? 6000 : 0;
    while (board.playing()) { const int now = next(board); jump = std::max(jump, abs(now - last)); last = now; assert(++frames <= 1921); }
    assert(jump < 2600 && abs(last) < 60);
    board.play(Sound::Ring, 110); board.play(Sound::Join); board.stop(Sound::Ring); alone.play(Sound::Join); for (int i = 0; i < 48000; ++i) assert(next(board) == next(alone)); assert(!board.playing());
  }

  // Sounds: they start, stay moderate, end softly and leave the voices alone.
  for (int s = 0; s < int(Sound::Count); ++s) {
    SoundBoard board; board.play(Sound(s));
    std::vector<int16_t> all; int blocks = 0;
    while (board.playing()) { int16_t out[1920] = {0}; board.mix(out, 960); all.insert(all.end(), out, out + 1920); assert(++blocks < 100); }
    int peak = 0, jump = 0; size_t last = 0;
    for (size_t i = 2; i < all.size(); ++i) { peak = std::max(peak, abs(all[i])); jump = std::max(jump, abs(all[i] - all[i - 2])); if (all[i]) last = i; assert(i % 2 == 0 || all[i] == all[i - 1]); }
    printf("%-10s %4zu ms, peak %5.1f%%, jump %d\n", sound_name(Sound(s)), last / 96, peak / 327.67, jump);
    assert(blocks >= 10 && peak > 2000 && peak < 11000 && jump < 2600 && abs(all[last]) < 60 && abs(all[2]) < 200);
    if (argc > 1) { FILE *f = fopen((std::string(argv[1]) + "/" + sound_name(Sound(s)) + ".wav").c_str(), "wb"); const std::string w = wav(2, 48000, 16, all); fwrite(w.data(), 1, w.size(), f); fclose(f); }
  }
  {
    SoundBoard board; int16_t out[1920];
    std::fill(out, out + 1920, int16_t(-123)); board.mix(out, 960); for (int16_t v : out) assert(v == -123);
    // Loud voices and many sounds: no wrap around, never more than four.
    for (int i = 0; i < 20; ++i) board.play(std::vector<int16_t>(4000, 30000));
    std::fill(out, out + 1920, int16_t(30000)); board.mix(out, 960); for (int16_t v : out) assert(v == 32767);
    board.clear(); assert(!board.playing()); board.play(std::vector<int16_t>()); assert(!board.playing());
    board.play({100, 200, 300, 400}); std::fill(out, out + 1920, int16_t(1)); board.mix(out, 960);
    assert(out[0] == 101 && out[1] == 201 && out[3] == 401 && out[4] == 1 && !board.playing());
  }

  // Files of the user.
  std::vector<int16_t> s;
  assert(SoundBoard::wav(wav(2, 48000, 16, {1, 2, 3, 4}), s) && s == (std::vector<int16_t>{1, 2, 3, 4}));
  assert(SoundBoard::wav(wav(1, 24000, 16, {100, 200}, 1, true), s) && s == (std::vector<int16_t>{100, 100, 150, 150, 200, 200, 200, 200}));
  assert(SoundBoard::wav(wav(1, 44100, 16, std::vector<int16_t>(44100, 7)), s) && s.size() == 96000);
  assert(SoundBoard::wav(wav(1, 8000, 16, std::vector<int16_t>(80000, 7)), s) && s.size() == 96000 * 3);
  assert(!SoundBoard::wav(wav(1, 48000, 8, {1}), s) && !SoundBoard::wav(wav(3, 48000, 16, {1, 2, 3}), s) && !SoundBoard::wav(wav(1, 48000, 16, {1}, 3), s));
  assert(!SoundBoard::wav("", s) && !SoundBoard::wav("RIFFxxxxWAVE", s) && !SoundBoard::wav("ID3 not a wav at all", s) && !SoundBoard::wav(wav(1, 48000, 16, {}), s));
  const std::string good = wav(2, 44100, 16, {1, 2, 3, 4, 5, 6}, 1, true);
  for (size_t i = 0; i < good.size(); ++i) { SoundBoard::wav(good.substr(0, i), s); std::string bad = good; bad[i] = char(0xff); SoundBoard::wav(bad, s); }
  puts("Alerts: mentions, notices, call cues and sounds tests passed");
}
'''

swiscord = (ROOT / "core/src/swiscord_client.cpp").read_text(encoding="utf-8")


def block(start, end):
    begin = swiscord.index(start)
    return swiscord[begin:swiscord.index(end, begin)]


# The real code of the client, with a folder of this computer as the card.
client = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <list>
#include <map>
#include <cmath>
#include <memory>
#include <swiscord/alerts.hpp>
#include <swiscord/notice_service.hpp>
#include <swiscord/private_calls.hpp>
#include <swiscord/swiscord_settings.hpp>
#include <swiscord/voice_directory.hpp>
#include <common/logger.hpp>
namespace SleepyDiscord {
enum { OK = 200 };
struct Server {}; struct User {};
template <class T> struct Snowflake { int64_t value; Snowflake(int64_t v = 0) : value(v) {} int64_t number() const { return value; } };
}
namespace NetworkWatch { int64_t now = 100000; int64_t clock() { return now; } }
unsigned long tick_count = 5000;
unsigned long armGetSystemTick() { return ++tick_count; }
int players = 0;
struct SwiscordAudioPlayer { SwiscordAudioPlayer() { ++players; } ~SwiscordAudioPlayer() { --players; } };
struct SwiscordClient {
  struct Roles { std::vector<int64_t> list; int64_t until = -1; };
  std::map<int64_t, Roles> _roles;
  Alerts::CallCues _call_cues; Alerts::Limiter _alert_limiter; int64_t _seen_at = -1; bool onScreen() const;
  std::shared_ptr<SwiscordAudioPlayer> _sound_player; int64_t _sound_until = 0;
  std::unique_ptr<SwiscordSettings> _settings = std::make_unique<SwiscordSettings>("settings.ini");
  IPCStruct::VoiceStatus _voice_status{}; IPCStruct::GoLiveStatus _go_live_status{};
  void *_current_voice_connection = nullptr; int64_t _voice_server = 0;
  VoiceDirectory _voice_members; std::list<int> voiceConnections; ChatService *_chat = nullptr;
  NoticeService *_notices = nullptr; std::vector<IPCStruct::DiscordChannel> _direct; std::string authorization() const { return "user-key"; }
  void onUnread(const std::vector<std::pair<std::string, int>> &);
  std::map<int64_t, std::vector<IPCStruct::DiscordChannel>> _channels; std::vector<IPCStruct::DiscordServer> _servers;
  struct Reply { int statusCode; std::string text; }; int asked = 0; int status = 200;
  Reply getMember(SleepyDiscord::Snowflake<SleepyDiscord::Server>, SleepyDiscord::Snowflake<SleepyDiscord::User>) { ++asked; return {status, R"({"roles":["60"]})"}; }
  SleepyDiscord::Snowflake<SleepyDiscord::User> getID() const { return 77; }
  void setOptions(const IPCStruct::Options &); void cue(Sound, int = 0); void notice(Sound, const std::string &, const std::string &, int, int64_t = 0, const std::string & = ""); void setNotices(NoticeService *); void messageLost(const std::string &);
  // Private calls: tests/test_private_calls.py
  PrivateCalls *_calls = nullptr; People _people; IPCStruct::IncomingCall _incoming{}; struct { int64_t at = -1; Alerts::Mention mention; } _late;
  void showMention(const Alerts::Mention &);
  void announce(int64_t, int64_t, int64_t, uint32_t); bool haveRole(int64_t, const std::vector<int64_t> &);
  void onMessageEvent(const std::string &); void tickAlerts();
};
''' + "#define SOUNDS_PATH \"sounds/\"\n" + \
    block("// ---- notices and sounds", "void SwiscordClient::tick() {") + r'''
std::vector<std::string> files() {
  std::vector<std::string> out; DIR *d = opendir("notifications"); assert(d);
  while (auto *e = readdir(d)) if (e->d_name[0] != '.') out.push_back(e->d_name);
  closedir(d); return out;
}
std::string take() {  // what Ultrahand does
  std::string all;
  for (auto &name : files()) {
    assert(name.compare(0, 8, "swiscord") == 0 && name.size() > 14 && name.substr(name.size() - 7) == ".notify");
    FILE *f = fopen(("notifications/" + name).c_str(), "rb"); char text[1000]; all.append(text, fread(text, 1, 1000, f)); fclose(f);
    remove(("notifications/" + name).c_str());
  }
  return all;
}
int main() {
  Language::use("it");
  mkdir("notifications", 0777);
  mkdir("icons", 0777);
  SwiscordClient c; int call = 0;
  // The slow part: requests, faces and files. Here it runs when asked.
  std::vector<std::string> requests; ChatService::Reply answer; std::string face = std::string(10000, 'f'); int faces = 0;
  const auto fetch = [&](const std::string &key, const char *method, const std::string &path, const std::string &body) { assert(key == "user-key"); requests.push_back(std::string(method) + " " + path + " " + body); return answer; };
  ChatService chat(fetch, [] { return NetworkWatch::now; });
  const auto service = [&] { return std::make_unique<NoticeService>(fetch, [] { return NetworkWatch::now; }, [&](int64_t user, const std::string &avatar) { ++faces; assert(user > 0 && avatar == "abc"); return face; }, chat, "notifications/", "icons/", [] { return armGetSystemTick(); }); };
  auto notices = service(); c.setNotices(notices.get());
  const auto exists = [](const std::string &name) { FILE *f = fopen(name.c_str(), "rb"); if (f) fclose(f); return f != nullptr; };
  const auto work = [&] { for (int i = 0; notices->step(); ++i) assert(i < 100); };
  const auto take = [&] { work(); std::string all = ::take(); NetworkWatch::now += 3000; work(); return all; };
  const auto files = [&] { work(); return ::files(); };
  const auto badges = [&] { IPCStruct::Badges b{}; notices->fill(b); std::string s; for (size_t i = 0; i < b.size; ++i) s += std::to_string(b.items[i].serverId) + "/" + std::to_string(b.items[i].channelId) + "=" + std::to_string(b.items[i].count) + ";"; return s; };
  c._current_voice_connection = &call; c._voice_server = 50; c._voice_status.channel.id = 42;
  c._voice_status.state = IPCStruct::VoiceConnectionState::Connected; c.voiceConnections.push_back(1);
  c.tickAlerts(); sound_board().clear();
  const auto state = [&](int64_t user, int64_t channel, uint32_t flags = 0, int64_t server = 50) {
    sound_board().clear(); NetworkWatch::now += 20000;
    const auto *known = c._voice_members.get(server, user); const int64_t was = known ? known->channel : 0; const uint32_t f = known ? known->flags : 0;
    c._voice_members.update(server, channel, user, user == 9 ? "" : "Marco", "", flags);
    c.announce(server, user, was, f); work(); return sound_board().playing();
  };
  // Someone comes in, mutes the microphone, streams, goes away.
  assert(state(5, 42)); std::string text = take();
  assert(text.find("\"title\":\"Marco\"") != std::string::npos && text.find("Ora è in vocale con te") != std::string::npos);
  assert(!state(5, 42, IPCStruct::MemberFlag::Muted) && take().empty());
  assert(state(5, 42, IPCStruct::MemberFlag::Streaming) && take().empty() && !state(5, 42, IPCStruct::MemberFlag::Streaming) && state(5, 42));
  assert(state(5, 43) && take().empty() && !state(5, 44) && state(5, 42) && !take().empty() && state(5, 0) && take().empty());
  assert(state(9, 42) && take().find("Una persona") != std::string::npos);  // name not known yet
  // Not us, not elsewhere, not outside a call.
  assert(!state(77, 42) && !state(6, 42, 0, 51) && !state(6, 43)); c._current_voice_connection = nullptr; assert(!state(6, 42) && take().empty());

  const auto message = [&](const std::string &more, int channel = 7) {
    sound_board().clear(); NetworkWatch::now += 20000;
    c.onMessageEvent(R"({"t":"MESSAGE_CREATE","op":0,"d":{"id":"900","guild_id":"50","channel_id":")" + std::to_string(channel) + R"(","type":0,"content":"vieni?","author":{"id":"5","username":"Marco"})" + more + "}}");
    work(); assert(sound_board().playing() == !::files().empty()); return take();
  };
  const std::string us = R"(,"mentions":[{"id":"77","username":"val"}])";
  assert(message(us).find("\"title\":\"Marco\",\"text\":\"vieni?\"") != std::string::npos && message("").empty());
  IPCStruct::DiscordServer server{}; server.id = 50; strcpy(server.name, "Il Bar"); c._servers.push_back(server);
  assert(message(us).find("Marco in Il Bar") != std::string::npos);
  IPCStruct::DiscordChannel channel{}; channel.id = 7; strcpy(channel.name, "generale"); c._channels[50].push_back(channel);
  assert(message(us).find("Marco in #generale") != std::string::npos);
  // Roles are asked once.
  assert(!message(R"(,"mention_roles":["60"])").empty() && message(R"(,"mention_roles":["61"])").empty() && c.asked == 1);
  c._roles.clear(); c.status = 500; assert(message(R"(,"mention_roles":["60"])").empty() && c.asked == 2);
  // The chat is already on screen.
  c._chat = &chat; chat.open("user-key", 77, 7); assert(message(us).empty() && !message(us, 8).empty()); chat.close(); assert(!message(us).empty());

  // The face of who writes, only while the notice is there.
  const auto direct = [&](const std::string &avatar, int channel = 90) {
    NetworkWatch::now += 20000;
    c.onMessageEvent(R"({"t":"MESSAGE_CREATE","op":0,"d":{"id":"900","channel_id":")" + std::to_string(channel) + R"(","type":0,"content":"ci sei?","author":{"id":"5","username":"Marco","avatar":)" + avatar + "}}}"); work();
  };
  faces = 0; direct("\"abc\""); assert(faces == 1 && ::files().size() == 1 && ::files()[0].compare(0, 10, "swiscord5-") == 0 && exists("icons/swiscord5.rgba"));
  { FILE *f = fopen("icons/swiscord5.rgba", "rb"); fseek(f, 0, SEEK_END); assert(ftell(f) == 10000); fclose(f); }
  direct("\"abc\""); assert(::files().size() == 2);  // two of the same person
  remove(("notifications/" + ::files()[0]).c_str()); NetworkWatch::now += 3000; work(); assert(exists("icons/swiscord5.rgba"));
  assert(take().find("\"title\":\"Marco\",\"text\":\"ci sei?\"") != std::string::npos && !exists("icons/swiscord5.rgba"));
  // The sound waits for the picture: they come together. Without a place for the
  // notice there is the sound alone, at once.
  { sound_board().clear(); NetworkWatch::now += 20000; bool early = false; c.notice(Sound::Mention, "a", "b", 4000, 5, "abc"); assert(!sound_board().playing());
    notices->onShown([&](Sound sound, bool shown) { early = !shown || ::files().size() != 1 || !exists("icons/swiscord5.rgba"); c.cue(sound, shown ? 110 : 0); });
    work(); assert(!early && sound_board().playing()); int16_t out[1920] = {0}; int quiet = 0; while (quiet < 20) { std::fill(out, out + 1920, int16_t(0)); sound_board().mix(out, 960); if (std::any_of(out, out + 1920, [](int16_t v) { return v != 0; })) break; ++quiet; }
    assert(quiet == 5); take(); c.setNotices(notices.get()); }
  // A call: no sound from here, never too many, one file at a time and nothing left when it ends.
  { NetworkWatch::now += 20000; sound_board().clear(); int heard = 0; notices->onShown([&](Sound, bool) { ++heard; });
    const auto call = [&](const char *picture) { NetworkWatch::now += 10; c.notice(Sound::Ring, "Marco", "chiama", 8000, 5, picture); work(); };
    for (int i = 0; i < 9; ++i) { call("abc"); assert(::files().size() == 1); } assert(!heard && !sound_board().playing() && exists("icons/swiscord5.rgba"));
    const std::string last = ::files()[0]; call("abc"); assert(::files().size() == 1 && ::files()[0] != last);
    for (int i = 0; i < 4; ++i) { c.notice(Sound::Join, "a", "b", 4000); work(); } assert(heard == 4 && ::files().size() == 5);  // the others still have their places
    notices->callOver(); work(); assert(::files().size() == 4 && take().find("chiama") == std::string::npos); NetworkWatch::now += 3000; work(); assert(!exists("icons/swiscord5.rgba"));
    call(""); assert(::files().size() == 1); c.notice(Sound::Ring, "Marco", "chiama", 8000, 5, ""); notices->callOver(); work(); assert(::files().empty());  // one still waiting does not come out afterwards
    notices->callOver(); c.notice(Sound::Ring, "Anna", "chiama", 8000, 6, ""); work(); assert(take().find("Anna") != std::string::npos);  // the next call does
    call(""); notices->forget(); work(); assert(::files().empty());
    c._settings->setNotices(false); call(""); assert(::files().empty() && !sound_board().playing()); c._settings->setNotices(true); NetworkWatch::now += 20000; c.setNotices(notices.get()); }
  // Without a picture, or if it does not arrive: our icon.
  faces = 0; direct("null"); assert(faces == 0 && ::files()[0].compare(0, 9, "swiscord-") == 0); take();
  face.clear(); direct("\"abc\""); assert(faces == 1 && ::files()[0].compare(0, 9, "swiscord-") == 0 && !exists("icons/swiscord5.rgba")); take(); face.assign(10000, 'f');
  // Ultrahand never takes it: nothing is left on the card anyway.
  direct("\"abc\""); NetworkWatch::now += 61000; work(); assert(::files().empty() && !exists("icons/swiscord5.rgba"));
  { IPCStruct::DiscordChannel d{}; d.id = 91; d.type = IPCStruct::DiscordChannelType::GROUP_DM; strcpy(d.name, "Torneo"); c._direct.push_back(d); d.id = 90; d.type = IPCStruct::DiscordChannelType::DM; strcpy(d.name, "Marco"); c._direct.push_back(d); }
  direct("null", 91); assert(take().find("Marco in Torneo") != std::string::npos); direct("null"); assert(take().find(" in ") == std::string::npos);

  // Red numbers: what Discord says at the start, then every call.
  notices->forget(); requests.clear(); c.onUnread({{"7", 2}, {"90", 1}, {"0", 5}, {"8", 0}}); assert(badges() == "0/7=2;0/90=1;");
  answer = {200, R"({"id":"7","guild_id":"50"})"}; notices->step(); assert(requests == std::vector<std::string>{"GET channels/7 "} && badges() == "50/7=2;0/90=1;");
  assert(!notices->step()); NetworkWatch::now += 600; answer = {200, R"({"id":"90","type":1})"}; work(); assert(badges() == "50/7=2;-1/90=1;" && requests.size() == 2);
  message(us); assert(badges() == "50/7=3;-1/90=1;"); direct("null"); assert(badges() == "50/7=3;-1/90=2;"); take(); message(""); assert(badges() == "50/7=3;-1/90=2;");
  // Notices turned off: the number stays.
  c._settings->setNotices(false); direct("null"); assert(::files().empty() && badges() == "50/7=3;-1/90=3;"); c._settings->setNotices(true);
  // Opened here: it is read, and Discord knows it, once. Opened elsewhere: too.
  requests.clear(); answer = {200, R"([{"id":"901","type":0,"content":"x","author":{"id":"5","username":"Marco"}}])"};
  chat.open("user-key", 77, 7); work(); assert(badges() == "50/7=3;-1/90=3;" && requests.empty());  // not loaded yet
  assert(chat.step() && requests.size() == 1); work(); assert(badges() == "-1/90=3;" && requests.size() == 2 && requests[1] == "POST channels/7/messages/901/ack {\"token\":null}"); work(); assert(requests.size() == 2);
  chat.close(); c.onMessageEvent(R"({"t":"MESSAGE_ACK","op":0,"d":{"channel_id":"90","message_id":"900"}})"); assert(badges().empty());
  c.onMessageEvent(R"({"t":"MESSAGE_ACK","op":0,"d":{"channel_id":"90","mention_count":4}})"); assert(badges().empty());
  // Refused, slow down, connected again with everything read.
  answer = {404, ""}; c.onUnread({{"15", 1}}); NetworkWatch::now += 600; work(); assert(badges().empty());
  requests.clear(); c.onUnread({{"15", 1}}); NetworkWatch::now += 90000; work(); assert(badges().empty() && requests.empty());  // asked once only
  answer = {429, "", 5000}; c.onUnread({{"16", 1}}); NetworkWatch::now += 600; requests.clear(); work(); NetworkWatch::now += 1000; work(); assert(requests.size() == 1 && badges() == "0/16=1;");
  c.onUnread({}); assert(badges().empty());
  { std::vector<std::pair<std::string, int>> many; for (int i = 1; i < 200; ++i) many.emplace_back(std::to_string(i), 1); c.onUnread(many); IPCStruct::Badges b{}; notices->fill(b); assert(b.size == 64); notices->forget(); assert(badges().empty()); }

  // Swiscord is open, in the app or in the panel: the sound alone. Closed for two seconds: as before.
  for (const Sound sound : {Sound::Mention, Sound::Join}) { NetworkWatch::now += 20000; c._seen_at = NetworkWatch::now; assert(c.onScreen()); sound_board().clear();
    c.notice(sound, "a", "b", 4000); assert(sound_board().playing()); work(); assert(files().empty());
    NetworkWatch::now += 1900; assert(c.onScreen()); NetworkWatch::now += 200; assert(!c.onScreen()); c.notice(sound, "a", "b", 4000); work(); assert(files().size() == 1); take(); }
  // A message of ours that did not leave: said over the game, without a picture. With Swiscord open only the sound.
  NetworkWatch::now += 20000; c._seen_at = -1; c.messageLost("Messaggio non inviato"); work(); { const auto text = take(); assert(text.find("Swiscord") != std::string::npos && text.find("Messaggio non inviato") != std::string::npos); }
  NetworkWatch::now += 20000; c._seen_at = NetworkWatch::now; sound_board().clear(); c.messageLost("x"); assert(sound_board().playing()); work(); assert(files().empty());
  NetworkWatch::now += 20000; c._seen_at = NetworkWatch::now; for (int i = 0; i < 9; ++i) c.notice(Sound::Join, "a", "b", 4000); c._seen_at = -1; c.notice(Sound::Join, "a", "b", 4000); work(); assert(files().size() == 1); take();  // those only heard do not take the place of the others
  c._seen_at = NetworkWatch::now + 20000; sound_board().clear(); direct("null"); assert(sound_board().playing() && files().empty() && badges().find("-1/90=") != std::string::npos); c._seen_at = -1; notices->forget();
  // Many at once: four notices, and the settings.
  NetworkWatch::now += 20000; for (int i = 0; i < 9; ++i) c.notice(Sound::Join, "a", "b", 4000); assert(files().size() == 4); take();
  c.setOptions({false, true, true}); assert(!c._settings->notices()); NetworkWatch::now += 20000; sound_board().clear(); c.notice(Sound::Join, "a", "b", 4000); assert(sound_board().playing() && files().empty());
  sound_board().clear(); c.setOptions({true, false, true}); c.cue(Sound::Join); assert(!sound_board().playing() && c._settings->notices());
  c.setOptions({true, true, true}); assert(sound_board().playing());  // a sample

  // Chats hidden: no message arrives as a notice, a sound or a number, and
  // nothing is asked. Voice still tells who comes in. Then all is as before.
  answer = {200, "[]"}; c.onUnread({{"7", 2}}); requests.clear(); chat.open("user-key", 77, 7); c._chat = &chat;
  // Private chats go on, also the one that is open.
  c.setOptions({true, true, false}); assert(chat.active() && badges().empty()); chat.close();
  assert(message(us, 8).empty() && badges().empty()); direct("null"); assert(badges() == "-1/90=1;" && sound_board().playing() && !take().empty()); notices->read(90, 0); requests.clear(); c._chat = nullptr; c._current_voice_connection = &call; state(8, 43); assert(state(8, 42) && !take().empty()); c._current_voice_connection = nullptr;
  c.setOptions({true, true, true}); assert(badges() == "0/7=2;" && !message(us, 8).empty()); c._chat = nullptr; notices->forget(); requests.clear();

  // The settings file: once, when the slider stands still, and never half.
  { const auto read = [](const char *name) { std::string s; char b[2000]; if (FILE *f = fopen(name, "rb")) { s.assign(b, fread(b, 1, 2000, f)); fclose(f); } return s; };
    const auto save = [](const char *name, const char *text) { FILE *f = fopen(name, "wb"); fputs(text, f); fclose(f); };
    remove("own.ini"); SwiscordSettings empty("own.ini"); assert(empty.token().empty() && empty.microphoneGain() == 1 && empty.outputVolume() == 1 && empty.microphoneThreshold() == 0 && empty.notices() && empty.sounds() && empty.chats());
    empty.tick(0); empty.tick(9000); assert(read("own.ini").empty());
    save("own.ini", "\xEF\xBB\xBF; mine\r\ntoken = \"abc.DEF=g\" \r\n\r\n[voice]\r\nmic_multiplier=1.500000\r\nmic_threshold=0.01\r\nglobal_audio_volume=nan\r\n[alerts]\r\nscreen=0\r\nsounds=1\r\n[other]\r\ntoken=no\r\n");
    SwiscordSettings s("own.ini"); assert(s.token() == "abc.DEF=g" && s.microphoneGain() == 1.5f && s.outputVolume() == 1 && !s.notices() && s.sounds() && s.chats());
    for (int i = 0; i < 20; ++i) { s.setOutputVolume(1 + i * 0.05f); s.tick(1000 + i * 100); } s.setOutputVolume(1.95f); s.setChats(false); s.tick(3000);
    assert(read("own.ini").find("[other]") != std::string::npos); s.tick(4999); assert(read("own.ini").find("[other]") != std::string::npos); s.tick(5000);
    SwiscordSettings again("own.ini"); assert(again.token() == "abc.DEF=g" && std::fabs(again.outputVolume() - 1.95f) < 0.001f && !again.chats() && !again.notices() && again.microphoneThreshold() == 0.01f && read("own.ini.new").empty());
    again.setToken("new"); assert(SwiscordSettings("own.ini").token() == "new"); again.setToken(""); assert(SwiscordSettings("own.ini").token().empty() && !SwiscordSettings("own.ini").chats());
    save("own.ini.new", "token=kept\n"); remove("own.ini"); assert(SwiscordSettings("own.ini").token() == "kept"); }

  // The audio output: only when nobody else has it, and given back.
  c.tickAlerts(); assert(players == 0); c.voiceConnections.clear(); c.tickAlerts(); assert(players == 1); c.tickAlerts(); assert(players == 1);
  sound_board().clear(); NetworkWatch::now += 200; c.tickAlerts(); assert(players == 1); NetworkWatch::now += 200; c.tickAlerts(); assert(players == 0);

  // A bad file of the user: our sound instead.
  mkdir("sounds", 0777); FILE *f = fopen("sounds/join.wav", "wb"); fputs("not a sound", f); fclose(f); c.cue(Sound::Join); assert(sound_board().playing());

  // Turned off halfway: only our leftovers go away.
  for (const char *n : {"notifications/swiscord-1.tmp", "notifications/swiscord-2.notify", "notifications/altro-3.notify"}) { f = fopen(n, "wb"); fputs("{}", f); fclose(f); }
  for (const char *n : {"icons/swiscord.rgba", "icons/swiscord5.rgba", "icons/altro.rgba", "notifications/swiscord5-4.notify"}) { f = fopen(n, "wb"); fputs("x", f); fclose(f); }
  notices = service(); c._notices = notices.get();
  assert(files() == std::vector<std::string>{"altro-3.notify"} && exists("icons/swiscord.rgba") && !exists("icons/swiscord5.rgba") && exists("icons/altro.rgba"));
  remove("notifications/altro-3.notify"); rmdir("notifications"); direct("\"abc\"");  // no Ultrahand
  assert(!exists("icons/swiscord5.rgba"));
  puts("Alerts: client, files and audio output tests passed");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-alerts-") as temp:
    temp = Path(temp)
    (temp / "stub/common").mkdir(parents=True)
    (temp / "stub/common/logger.hpp").write_text("#pragma once\nnamespace Logger { inline void write(const char *, ...) {} }\n")
    (temp / "client.cpp").write_text(client, encoding="utf-8")
    subprocess.run([
        "g++", "-std=c++17", "-O1", "-Wall", "-D_GNU_SOURCE", "-I" + str(temp / "stub"),
        "-I" + str(ROOT / "include"), "-I" + str(ROOT / "third_party/sleepy-discord/include"),
        str(temp / "client.cpp"), str(ROOT / "common/src/ipc_structures.cpp"), str(ROOT / "common/src/language.cpp"), str(ROOT / "core/src/swiscord_settings.cpp"),
        "-o", str(temp / "client"),
    ], check=True)
    subprocess.run([str(temp / "client")], cwd=temp, check=True)
    cpp, binary = temp / "alerts_test.cpp", temp / "alerts_test"
    cpp.write_text(source, encoding="utf-8")
    subprocess.run([
        "g++", "-std=c++17", "-O1", "-Wall", "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
        "-I" + str(ROOT / "include"), "-I" + str(ROOT / "third_party/sleepy-discord/include"),
        str(cpp), str(ROOT / "common/src/ipc_structures.cpp"), str(ROOT / "common/src/language.cpp"), "-o", str(binary),
    ], check=True)
    folder = [sys.argv[sys.argv.index("--wav") + 1]] if "--wav" in sys.argv else []
    subprocess.run([str(binary)] + folder, check=True)
