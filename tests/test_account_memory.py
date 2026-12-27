#!/usr/bin/env python3
"""Host stress tests for bounded account caches and lightweight REST parsing."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "core/src/swiscord_client.cpp").read_text()
methods = source[source.index("inline IPCStruct::DiscordChannel create_ipc_channel"):
                 source.index("void SwiscordClient::hideChannels")]

harness = r'''
#include <algorithm>
#include <cassert>
#include <codecvt>
#include <locale>
#include <map>
#include <sleepy_discord/snowflake.h>
#include <swiscord/discord_list_parser.hpp>
#include <swiscord/gateway_events.hpp>
#include <swiscord/chat_feed.hpp>
#include <swiscord/voice_directory.hpp>
namespace Logger { void write(const char *, ...) {} }
namespace SleepyDiscord {
enum { OK = 200 };
struct Server {};
struct User { Snowflake<User> ID; std::string username, globalName, avatar; };
struct ServerMember { std::string nick; User user; };
struct Channel {
  enum { SERVER_VOICE = 2, SERVER_CATEGORY = 4 };
  Snowflake<Channel> ID;
  Snowflake<Server> serverID;
  std::string name;
  int type = 2;
  int position = 0;
  Snowflake<Channel> parentID;
};
struct VoiceState {
  Snowflake<Server> serverID;
  Snowflake<User> userID;
  Snowflake<Channel> channelID;
  bool mute = false, deaf = false, selfMute = false, selfDeaf = false, suppress = false, selfStream = false;
  ServerMember serverMember;
};
}
class SwiscordClient {
 public:
  std::map<int64_t, std::vector<IPCStruct::DiscordChannel>> _channels;
  VoiceDirectory _voice_members;
  struct {
    SleepyDiscord::Snowflake<SleepyDiscord::Server> serverID;
    SleepyDiscord::Snowflake<SleepyDiscord::Channel> channelID;
  } _current_voice_context;
  IPCStruct::VoiceStatus _voice_status{};
  bool _voice_moved = false;
  SleepyDiscord::Snowflake<SleepyDiscord::User> getID() const { return {}; }
  int fetches = 0;
  int64_t announced_from = -1;
  void announce(int64_t, int64_t, int64_t old_channel, uint32_t) { announced_from = old_channel; }
  std::vector<IPCStruct::DiscordChannel> _direct;
  const std::vector<IPCStruct::DiscordChannel> &getDirectChannels() { return _direct; }
  void hideChannels(int64_t, const std::string &, std::vector<IPCStruct::DiscordChannel> &) {}
  struct Response { int statusCode; std::string text; };
  Response getServerChannels(const SleepyDiscord::Snowflake<SleepyDiscord::Server> &id) {
    ++fetches;
    return id.number() == 99999 ? Response{500, "{}"} :
        Response{200, R"([{"id":"42","name":"Voice","type":2}])"};
  }
  std::vector<IPCStruct::DiscordChannel> *getChannelsPtr(
      const SleepyDiscord::Snowflake<SleepyDiscord::Server> &id) {
    auto it = _channels.find(id.number());
    return it == _channels.end() ? nullptr : &it->second;
  }
  std::vector<IPCStruct::DiscordChannel> *getChannelsPtr(const SleepyDiscord::Channel &channel) {
    return getChannelsPtr(channel.serverID);
  }
  void onChannel(SleepyDiscord::Channel);
  void onEditChannel(SleepyDiscord::Channel);
  void onDeleteChannel(SleepyDiscord::Channel);
  bool fillChannels(const SleepyDiscord::Snowflake<SleepyDiscord::Server> &);
  const std::vector<IPCStruct::DiscordChannel> &getCachedChannels(int64_t);
  void onEditVoiceState(const SleepyDiscord::VoiceState &);
  int asked_people = 0; void knowPeople() { ++asked_people; }
  // Private calls have a test of their own: tests/test_private_calls.py
  struct Calls { void quiet(int64_t, int64_t) {} } *_calls = nullptr; void updateIncoming() {}
  IPCStruct::DiscordUser person(int64_t user) const { return IPCStruct::create_discord_user(user, user == 41 ? "Anna" : "", ""); }
  void onMemberChunk(SleepyDiscord::Snowflake<SleepyDiscord::Server>, std::vector<SleepyDiscord::ServerMember>);
};
'''

checks = r'''
int main() {
  using ID = SleepyDiscord::Snowflake<SleepyDiscord::Server>;
  assert(ID().number() == 0 && ID("bad").number() == 0);
  assert(ID("9223372036854775808").number() == 0);
  assert(ID("1234junk").number() == 0 && ID("-1").number() == 0);
  assert(ID("9223372036854775807").number() == INT64_MAX);
  SwiscordClient client;
  SleepyDiscord::Channel channel;
  channel.ID = std::string("7");
  // No guild ID is normal for DMs. No exceptions or REST requests permitted.
  client.onChannel(channel);
  client.onEditChannel(channel);
  client.onDeleteChannel(channel);
  for (int i = 1; i <= 10000; ++i) {
    channel.serverID = std::to_string(i);
    client.onChannel(channel);
    client.onEditChannel(channel);
    client.onDeleteChannel(channel);
  }
  assert(client.fetches == 0 && client._channels.empty());
  client._current_voice_context.serverID = std::string("1");
  assert(client.getCachedChannels(1).size() == 1);
  for (int i = 2; i <= 200; ++i) {
    assert(client.getCachedChannels(i).size() == 1);
    assert(client._channels.size() <= SwiscordLimits::cached_guilds);
    assert(client._channels.count(1) == 1);
  }
  int fetches = client.fetches;
  assert(client.getCachedChannels(0).empty() && client.fetches == fetches);
  assert(client.getCachedChannels(99999).empty());
  assert(client._channels.count(99999) == 0); // errors do not poison the cache.
  client.getCachedChannels(99999);
  assert(client.fetches == fetches + 2); // retries still possible.
  SleepyDiscord::VoiceState state;
  client._current_voice_context.channelID = std::string("1");
  state.serverID = std::string("9");
  state.channelID = std::string("1");
  state.userID = std::string("1");
  state.selfMute = true;
  client.onEditVoiceState(state);
  assert(client._voice_members.entries().size() == 1);
  assert(client._voice_members.entries()[0].flags == IPCStruct::MemberFlag::Muted);
  assert(client.announced_from == 0);  // it was nowhere before
  client.onEditVoiceState(state);
  assert(client.announced_from == 1);
  // The name asked to Discord afterwards: server nickname, then global name.
  SleepyDiscord::ServerMember member;
  member.user.ID = std::string("1");
  member.user.username = "marco_92";
  client.onMemberChunk(state.serverID, {member});
  assert(!strcmp(client._voice_members.entries()[0].user.name, "marco_92"));
  member.user.globalName = "Marco";
  client.onMemberChunk(state.serverID, {member});
  assert(!strcmp(client._voice_members.entries()[0].user.name, "Marco"));
  // Private calls have no server and do not tell the names.
  SleepyDiscord::VoiceState call;
  call.channelID = std::string("501");
  call.userID = std::string("41");
  client.onEditVoiceState(call);
  assert(client.asked_people == 0 && !strcmp(client._voice_members.get(IPCStruct::direct_messages, 41)->user.name, "Anna"));
  call.userID = std::string("42");
  client.onEditVoiceState(call);
  assert(client.asked_people == 1 && client._voice_members.others(501, 41) == 1);
  call.channelID = {};
  client.onEditVoiceState(call);
  assert(client.asked_people == 1 && !client._voice_members.get(IPCStruct::direct_messages, 42));
  for (int i = 2; i <= 10000; ++i) {
    state.channelID = std::to_string(i % 50 + 1);
    state.userID = std::to_string(i);
    client.onEditVoiceState(state);
    assert(client._voice_members.entries().size() <= SwiscordLimits::voice_members);
  }
  state.userID = std::string("1");
  state.channelID = std::string("0");
  client.onEditVoiceState(state);
  assert(!client._voice_members.get(9, 1));
  // A 200-guild account is represented by compact IPC rows, not Server models.
  std::string guilds = "[";
  for (int i = 1; i <= 250; ++i) {
    if (i > 1) guilds += ",";
    guilds += "{\"id\":\"" + std::to_string(i) + "\",\"name\":\"Guild\",\"roles\":[{\"id\":\"999\",\"name\":\"ignore\"}]}";
  }
  guilds += "]";
  std::vector<IPCStruct::DiscordServer> servers;
  assert(DiscordLists::parse(guilds, servers, IPCStruct::max_servers));
  assert(servers.size() == 200 && servers.back().id == 200);
  std::string channels = "[";
  for (int i = 1; i <= 1000; ++i) {
    if (i > 1) channels += ",";
    channels += "{\"id\":\"" + std::to_string(i) + "\",\"name\":\"Channel\",\"type\":" +
                std::to_string(i % 2 ? 13 : i % 4 ? 0 : 2) + ",\"permission_overwrites\":[{\"id\":\"999\",\"type\":0}]}";
  }
  channels += "]";
  std::vector<IPCStruct::DiscordChannel> voices;
  assert(DiscordLists::parse(channels, voices, 500, 123));
  assert(voices.size() == 500 && voices.back().serverId == 123 && voices.back().id == 1000);
  assert(!DiscordLists::parse("{\"message\":\"error\"}", voices, 500) && voices.empty());
  assert(!DiscordLists::parse("[{\"id\":\"1\"}", servers, 200) && servers.empty());
  std::string buffer;
  assert(SwiscordLimits::append(buffer, "1234", 4, 4));
  assert(!SwiscordLimits::append(buffer, "5", 1, 4) && buffer == "1234");
  // IPC names must remain valid UTF-8 at every 31-byte truncation boundary.
  std::wstring_convert<std::codecvt_utf8_utf16<char16_t>, char16_t> convert;
  for (int prefix = 0; prefix <= 40; ++prefix) {
    std::string name(prefix, 'x');
    name += u8"😀猫è vocal channel";
    auto server = IPCStruct::create_discord_server(name, 1);
    auto voice = IPCStruct::create_discord_channel(name, 1, 2, IPCStruct::DiscordChannelType::SERVER_VOICE);
    auto user = IPCStruct::create_discord_user(3, name, "");
    convert.from_bytes(server.name);
    convert.from_bytes(voice.name);
    convert.from_bytes(user.name);
    assert(std::strlen(server.name) <= 31);
  }
  assert(!swiscord_gateway_event("MESSAGE_CREATE"));
  assert(swiscord_gateway_event("VOICE_STATE_UPDATE") && swiscord_gateway_event("VOICE_SERVER_UPDATE"));
  puts("Account memory regression tests passed");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-account-") as temp:
    temp = Path(temp)
    cpp = temp / "account.cpp"
    cpp.write_text(harness + methods + checks)
    binary = temp / "account"
    subprocess.run([
        "g++", "-std=c++17", "-O1", "-Wno-deprecated-declarations",
        "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
        "-I" + str(ROOT / "include"),
        "-I" + str(ROOT / "third_party/sleepy-discord/include"),
        "-I" + str(ROOT / "third_party/sleepy-discord/include/sleepy_discord"),
        str(cpp), str(ROOT / "common/src/ipc_structures.cpp"), str(ROOT / "common/src/language.cpp"),
        "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary)], check=True)
